/*
 * statusled.c — 초록·빨강 상태 LED 드라이버 (담당 B)
 *
 * /dev/statusled 에 1바이트를 쓰면
 *   bit0 → 초록 LED (GPIO 20)
 *   bit1 → 빨강 LED (GPIO 12)
 * 을 켜거나 끈다.  예) 0x01 초록, 0x02 빨강, 0x03 둘 다, 0x00 끔
 *
 * 빨강은 원래 GPIO 21 이었지만, 21번 핀에서 LED가 켜지지 않아 GPIO 12 로 옮겼다.
 */

#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/io.h>

/* GPIO 레지스터 (BCM2711, docs/team_rules.md 1번과 같은 이름) */
#define GPIO_BASE   0xFE200000
#define GPIO_SIZE   0xF4
#define GPFSEL0     0x00    /* GPIO 0~9 의 기능 선택. 다음 레지스터는 4바이트씩 뒤 */
                            /* GPFSEL1 = 0x04 (10~19), GPFSEL2 = 0x08 (20~29) */
#define GPSET0      0x1C    /* 1을 쓴 핀만 HIGH */
#define GPCLR0      0x28    /* 1을 쓴 핀만 LOW */

#define LED_G       20      /* 초록 */
#define LED_R       12      /* 빨강 */

static void __iomem *gpio_base;

/* 핀 하나를 출력으로 만든다.
 * GPFSEL 레지스터 하나가 핀 10개를 맡는다 (핀 하나당 3비트).
 *   초록(20) → GPFSEL2 : LCD(22~25, 27), 버튼(26) 핀과 같이 쓴다
 *   빨강(12) → GPFSEL1 : 하양 LED(16), LCD D7(18), 학습 버튼(19) 핀과 같이 쓴다
 * 그래서 통째로 덮어쓰지 않고 내 3비트만 지우고 다시 쓴다. */
static void set_output(int pin)
{
    int reg = GPFSEL0 + (pin / 10) * 4;     /* 몇 번째 GPFSEL 인지 */
    int shift = (pin % 10) * 3;             /* 그 안에서 몇 번 비트부터인지 */
    u32 val = readl(gpio_base + reg);

    val &= ~(0x7 << shift);     /* 내 3비트만 0으로 */
    val |= (0x1 << shift);      /* 001 = 출력 */
    writel(val, gpio_base + reg);
}

/* LED 하나를 켜거나 끈다.
 * GPSET0/GPCLR0 는 1을 쓴 비트만 동작하고 0은 무시하므로,
 * 읽지 않고 바로 써도 다른 모듈의 핀을 건드리지 않는다. */
static void led_set(int pin, int on)
{
    if (on)
        writel(1 << pin, gpio_base + GPSET0);
    else
        writel(1 << pin, gpio_base + GPCLR0);
}

/* 사용자 프로그램이 write() 하면 불리는 함수 */
static ssize_t statusled_write(struct file *file, const char __user *buf,
                               size_t len, loff_t *off)
{
    u8 val;

    if (len < 1)
        return -EINVAL;

    /* 사용자 메모리는 커널이 직접 읽으면 안 되므로 get_user 로 가져온다 */
    if (get_user(val, buf))
        return -EFAULT;

    led_set(LED_G, val & 0x01);
    led_set(LED_R, val & 0x02);

    return 1;   /* 1바이트 처리했다 */
}

static const struct file_operations statusled_fops = {
    .owner = THIS_MODULE,
    .write = statusled_write,
};

/* misc_register 하면 /dev/statusled 가 자동으로 생긴다 */
static struct miscdevice statusled_dev = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = "statusled",
    .fops  = &statusled_fops,
};

static int __init statusled_init(void)
{
    int ret;

    gpio_base = ioremap(GPIO_BASE, GPIO_SIZE);
    if (!gpio_base)
        return -ENOMEM;

    set_output(LED_G);
    set_output(LED_R);
    led_set(LED_G, 0);
    led_set(LED_R, 0);

    /* 하드웨어 준비가 끝난 뒤에 장치를 연다.
     * 먼저 열면 준비 전에 write 가 들어올 수 있다. */
    ret = misc_register(&statusled_dev);
    if (ret) {
        iounmap(gpio_base);
        return ret;
    }

    pr_info("statusled: loaded\n");
    return 0;
}

static void __exit statusled_exit(void)
{
    /* init 의 역순. 장치를 먼저 닫아서 새 write 가 못 들어오게 한다 */
    misc_deregister(&statusled_dev);

    led_set(LED_G, 0);
    led_set(LED_R, 0);
    /* GPFSEL 은 0으로 되돌리지 않는다 — LCD·버튼 설정까지 지워진다 */

    iounmap(gpio_base);
    pr_info("statusled: unloaded\n");
}

module_init(statusled_init);
module_exit(statusled_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Green/red status LED driver");
