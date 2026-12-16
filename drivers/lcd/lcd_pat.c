#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/uaccess.h>

#define DEVICE_NAME "lcd"

/* 팀 공통 레지스터 정의 (BCM2711) */
#define GPIO_BASE   0xFE200000
#define GPIO_SIZE   0xF4

#define GPFSEL1     0x04
#define GPFSEL2     0x08
#define GPSET0      0x1C
#define GPCLR0      0x28
#define GPLEV0      0x34
#define GPPUPPDN1   0xE8

/* LCD1602 4비트 배선 핀 (BCM 번호, RW는 GND 고정) */
#define PIN_RS 27   /* 0=명령, 1=데이터 */
#define PIN_E  22   /* Enable 펄스 */
#define PIN_D4 25
#define PIN_D5 24
#define PIN_D6 23
#define PIN_D7 18

/* ioctl 명령: 화면 지우기 */
#define LCD_IOC_MAGIC 0xBD
#define LCD_CLEAR     _IO(LCD_IOC_MAGIC, 0)

/* 1줄 16바이트 × 2줄 = 전체 32바이트 */
#define LCD_LINE_LEN  16
#define LCD_BUF_LEN   32

static void __iomem *gpio_base;

/*
 * CGRAM 사용자 정의 문자 (각 5x8 도트, 8바이트)
 * 0x00, 0x01: 기쁜 얼굴 (두 칸)
 * 0x02, 0x03: 갸웃하는 얼굴 (두 칸)
 * 0x04, 0x05: 자는 얼굴 (두 칸)
 */
static const uint8_t cgram_faces[6][8] = {
    /* 0x00: 기쁜 얼굴 왼쪽 — ^ 눈 + 웃는 입 왼쪽 */
    { 0x00, 0x04, 0x0A, 0x00, 0x00, 0x10, 0x0F, 0x00 },
    /* 0x01: 기쁜 얼굴 오른쪽 */
    { 0x00, 0x04, 0x0A, 0x00, 0x00, 0x01, 0x1E, 0x00 },
    /* 0x02: 갸웃 왼쪽 — 동그란 눈 + 비스듬한 입 */
    { 0x00, 0x0E, 0x0A, 0x0E, 0x00, 0x00, 0x03, 0x00 },
    /* 0x03: 갸웃 오른쪽 — 가는 눈 + 비스듬한 입 */
    { 0x00, 0x00, 0x00, 0x0E, 0x00, 0x18, 0x00, 0x00 },
    /* 0x04: 자는 얼굴 왼쪽 — 감은 눈 + 작은 입 */
    { 0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x01, 0x00 },
    /* 0x05: 자는 얼굴 오른쪽 */
    { 0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x10, 0x00 },
};

/*
 * GPFSEL 레지스터는 핀 하나당 3비트를 쓰므로,
 * 내 핀 자리(3비트)만 지우고 출력(001)을 넣어 다시 쓴다.
 */
static void set_gpio_output(int pin)
{
    uint32_t offset;
    uint32_t val;
    int shift;

    if (pin >= 10 && pin <= 19) {
        offset = GPFSEL1;
    } else if (pin >= 20 && pin <= 29) {
        offset = GPFSEL2;
    } else {
        return;
    }

    shift = (pin % 10) * 3;
    val = readl((uint8_t __iomem *)gpio_base + offset);
    val &= ~(0x7U << shift); // 내 핀 3비트만 지움
    val |= (0x1U << shift);
    writel(val, (uint8_t __iomem *)gpio_base + offset);
}

/* GPSET0은 1인 핀만 High, GPCLR0은 1인 핀만 Low로 만든다 */
static void write_pin(int pin, int value)
{
    uint32_t offset = value ? GPSET0 : GPCLR0;
    writel(1U << pin, (uint8_t __iomem *)gpio_base + offset);
}

/* Enable 핀을 High -> Low로 내려 LCD가 핀 값을 읽어가게 한다 */
static void pulse_enable(void)
{
    write_pin(PIN_E, 1);
    udelay(1);
    write_pin(PIN_E, 0);
    udelay(50);
}

/* 4비트 모드이므로 4비트씩 나눠 보낸다 */
static void send_nibble(uint8_t nibble)
{
    write_pin(PIN_D4, (nibble >> 0) & 0x1);
    write_pin(PIN_D5, (nibble >> 1) & 0x1);
    write_pin(PIN_D6, (nibble >> 2) & 0x1);
    write_pin(PIN_D7, (nibble >> 3) & 0x1);
    pulse_enable();
}

/* RS=0: 제어 명령 전송 (상위 4비트 -> 하위 4비트) */
static void lcd_send_cmd(uint8_t cmd)
{
    write_pin(PIN_RS, 0);
    send_nibble((cmd >> 4) & 0x0F);
    send_nibble(cmd & 0x0F);

    if (cmd == 0x01 || cmd == 0x02) {
        msleep(2);
    } else {
        udelay(50);
    }
}

/* RS=1: 문자 또는 CGRAM 데이터 전송 */
static void lcd_send_data(uint8_t data)
{
    write_pin(PIN_RS, 1);
    send_nibble((data >> 4) & 0x0F);
    send_nibble(data & 0x0F);
    udelay(50);
}

/* CGRAM 0x00~0x05 슬롯에 표정 도트 데이터를 미리 등록한다 */
static void lcd_load_cgram(void)
{
    int ch, row;

    for (ch = 0; ch < 6; ch++) {
        lcd_send_cmd(0x40 | (ch << 3)); // CGRAM에 6칸 미리 등록
        for (row = 0; row < 8; row++) {
            lcd_send_data(cgram_faces[ch][row] & 0x1F);
        }
    }
}

/* LCD 초기화 후 CGRAM 표정을 등록하고 커서를 1행 첫 칸으로 둔다 */
static void lcd_hw_init(void)
{
    msleep(50);

    write_pin(PIN_RS, 0);
    send_nibble(0x03);
    msleep(5);
    send_nibble(0x03);
    udelay(150);
    send_nibble(0x03);
    udelay(150);
    send_nibble(0x02);
    udelay(150);

    lcd_send_cmd(0x28); /* 4비트 모드, 2줄, 5x8 폰트 */
    lcd_send_cmd(0x0C); /* 화면 켜기, 커서 끄기 */
    lcd_send_cmd(0x06); /* 입력 시 커서 오른쪽 이동 */
    lcd_send_cmd(0x01); /* 화면 지우기 */

    lcd_load_cgram();
    lcd_send_cmd(0x80); /* DDRAM 1행 첫 칸으로 복귀 */
}

static int lcd_open(struct inode *inode, struct file *file)
{
    pr_info("%s: opened\n", DEVICE_NAME);
    return 0;
}

static int lcd_release(struct inode *inode, struct file *file)
{
    pr_info("%s: closed\n", DEVICE_NAME);
    return 0;
}

/*
 * 정확히 32바이트(1행 16B + 2행 16B)만 받는다.
 * 32바이트가 아니면 -EINVAL을 반환해 거부한다.
 */
static ssize_t lcd_write(struct file *file, const char __user *ubuf, size_t len, loff_t *off)
{
    uint8_t kbuf[LCD_BUF_LEN];
    int i;

    if (len != LCD_BUF_LEN) {
        pr_warn("%s: write rejected, expected %d bytes but got %zu\n",
                DEVICE_NAME, LCD_BUF_LEN, len);
        return -EINVAL;
    }

    if (copy_from_user(kbuf, ubuf, LCD_BUF_LEN)) {
        return -EFAULT;
    }

    /* 1행 (0x80) */
    lcd_send_cmd(0x80);
    for (i = 0; i < LCD_LINE_LEN; i++) {
        lcd_send_data(kbuf[i]);
    }

    /* 2행 (0xC0) */
    lcd_send_cmd(0xC0);
    for (i = LCD_LINE_LEN; i < LCD_BUF_LEN; i++) {
        lcd_send_data(kbuf[i]);
    }

    return LCD_BUF_LEN;
}

static long lcd_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    switch (cmd) {
    case LCD_CLEAR:
        lcd_send_cmd(0x01);  // ioctl로 화면 지우기
        return 0;
    default:
        return -ENOTTY;
    }
}

static const struct file_operations lcd_fops = {
    .owner          = THIS_MODULE,
    .open           = lcd_open,
    .release        = lcd_release,
    .write          = lcd_write,
    .unlocked_ioctl = lcd_ioctl,
};

static struct miscdevice lcd_miscdev = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = DEVICE_NAME,
    .fops  = &lcd_fops,
    .mode  = 0666,
};

static int __init lcd_driver_init(void)
{
    int ret;

    gpio_base = ioremap(GPIO_BASE, GPIO_SIZE);
    if (!gpio_base) {
        pr_err("%s: ioremap failed\n", DEVICE_NAME);
        return -ENOMEM;
    }

    set_gpio_output(PIN_RS);
    set_gpio_output(PIN_E);
    set_gpio_output(PIN_D4);
    set_gpio_output(PIN_D5);
    set_gpio_output(PIN_D6);
    set_gpio_output(PIN_D7);

    /* 모듈 적재 시 자기 핀은 출력 LOW로 시작 */
    write_pin(PIN_RS, 0);
    write_pin(PIN_E, 0);
    write_pin(PIN_D4, 0);
    write_pin(PIN_D5, 0);
    write_pin(PIN_D6, 0);
    write_pin(PIN_D7, 0);

    lcd_hw_init();

    ret = misc_register(&lcd_miscdev);
    if (ret) {
        pr_err("%s: misc_register failed (%d)\n", DEVICE_NAME, ret);
        iounmap(gpio_base);
        return ret;
    }

    pr_info("%s: loaded\n", DEVICE_NAME);
    return 0;
}

static void __exit lcd_driver_exit(void)
{
    lcd_send_cmd(0x01);

    /* 내 핀만 LOW로 내리고, GPFSEL은 건드리지 않는다 */
    write_pin(PIN_RS, 0);
    write_pin(PIN_E, 0);
    write_pin(PIN_D4, 0);
    write_pin(PIN_D5, 0);
    write_pin(PIN_D6, 0);
    write_pin(PIN_D7, 0);

    misc_deregister(&lcd_miscdev);

    if (gpio_base) {
        iounmap(gpio_base);
    }

    pr_info("%s: unloaded\n", DEVICE_NAME);
}

module_init(lcd_driver_init);
module_exit(lcd_driver_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("LCD Driver Owner");
MODULE_DESCRIPTION("HD44780 4-bit LCD1602 misc character driver with CGRAM expressions");