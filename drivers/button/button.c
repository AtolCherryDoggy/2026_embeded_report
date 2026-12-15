
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/ktime.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/io.h>
#include <linux/errno.h>
#include <linux/version.h>

/* GPIO 번호 */
#define BTN_IN      (512 + 26)
#define BTN_LEARN   (512 + 19)
#define LED_W       16

/* 버튼 설정 */
#define TAPS        5
#define DEBOUNCE_MS 200
#define RESET_MS    2000
#define LED_MS      50

/* GPIO 레지스터 주소 */
#define GPIO_BASE   0xFE200000
#define GPIO_SIZE   0xF4

#define GPFSEL1     0x04
#define GPFSEL2     0x08
#define GPSET0      0x1C
#define GPCLR0      0x28
#define GPLEV0      0x34
#define GPPUPPDN1   0xE8

/* 이벤트 구조체: 총 20바이트 */
struct btn_event {
    u32 type;       /* 0: 일반 입력 완료, 1: 학습 버튼 */
    u32 gaps[4];    /* 시간 간격(us), type이 0일 때 유효 */
};

/* GPIO 레지스터 주소 */
static void __iomem *gpio_base;

/* 버튼 시간 기록 */
static ktime_t taps[TAPS];
static int tap_n;

/* 디바운스 */
static unsigned long last_in_j;
static unsigned long last_lrn_j;

/* 이벤트 저장 */
static struct btn_event pending;
static int has_event;

static DEFINE_SPINLOCK(event_lock);
static DEFINE_MUTEX(read_mutex);
static DECLARE_WAIT_QUEUE_HEAD(wq);

/* LED 타이머 */
static struct timer_list led_timer;

/* IRQ 번호 */
static int irq_in;
static int irq_learn;


/* 흰색 LED 켜기 */
static void led_on(void)
{
    writel(1 << LED_W, gpio_base + GPSET0);
}

/* 흰색 LED 끄기 */
static void led_off(struct timer_list *t)
{
    writel(1 << LED_W, gpio_base + GPCLR0);
}

/* 커널 버전에 따른 타이머 종료 */
static void stop_led_timer(void)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 15, 0)
    timer_delete_sync(&led_timer);
#else
    del_timer_sync(&led_timer);
#endif
}


/* 일반 버튼 인터럽트 */
static irqreturn_t input_isr(int irq, void *dev_id)
{
    unsigned long flags;
    ktime_t now;
    int i;

    spin_lock_irqsave(&event_lock, flags);

    /* 디바운스: 200ms */
    if (time_before(jiffies,
                    last_in_j + msecs_to_jiffies(DEBOUNCE_MS))) {
        spin_unlock_irqrestore(&event_lock, flags);
        return IRQ_HANDLED;
    }

    last_in_j = jiffies;

    /* 현재 입력 시간 */
    now = ktime_get();

    /* 이전 입력과 2초 이상 차이 나면 기록 초기화 */
    if (tap_n > 0 &&
        ktime_to_ms(ktime_sub(now, taps[tap_n - 1])) > RESET_MS) {
        tap_n = 0;
    }

    /* 입력 시간 저장 */
    if (tap_n < TAPS) {
        taps[tap_n] = now;
        tap_n++;
    }

    /* LED 50ms 켜기 */
    led_on();
    mod_timer(&led_timer, jiffies + msecs_to_jiffies(LED_MS));

    /* 5번 입력 완료 */
    if (tap_n == TAPS) {
        pending.type = 0;

        /* 4개의 시간 간격 계산 */
        for (i = 0; i < 4; i++) {
            pending.gaps[i] =
                (u32)ktime_to_us(ktime_sub(taps[i + 1], taps[i]));
        }

        /* 다음 입력을 위해 초기화 */
        tap_n = 0;

        has_event = 1;
        wake_up_interruptible(&wq);
    }

    spin_unlock_irqrestore(&event_lock, flags);

    return IRQ_HANDLED;
}


/* 학습 버튼 인터럽트 */
static irqreturn_t learn_isr(int irq, void *dev_id)
{
    unsigned long flags;
    int i;

    spin_lock_irqsave(&event_lock, flags);

    /* 디바운스: 200ms */
    if (time_before(jiffies,
                    last_lrn_j + msecs_to_jiffies(DEBOUNCE_MS))) {
        spin_unlock_irqrestore(&event_lock, flags);
        return IRQ_HANDLED;
    }

    last_lrn_j = jiffies;

    /* 학습 버튼 이벤트 즉시 생성 */
    pending.type = 1;

    /* 학습 이벤트에서는 시간 간격을 사용하지 않음 */
    for (i = 0; i < 4; i++) {
        pending.gaps[i] = 0;
    }

    /* 진행 중이던 일반 입력 기록 초기화 */
    tap_n = 0;

    has_event = 1;

    spin_unlock_irqrestore(&event_lock, flags);

    wake_up_interruptible(&wq);

    return IRQ_HANDLED;
}


/* 사용자 프로그램에서 이벤트 읽기 */
static ssize_t btn_read(struct file *file,
                        char __user *buf,
                        size_t len,
                        loff_t *offset)
{
    struct btn_event event;
    unsigned long flags;

    /* 정확히 20바이트만 읽기 */
    if (len != sizeof(struct btn_event))
        return -EINVAL;

    /* 동시에 여러 번 읽는 것 방지 */
    if (mutex_lock_interruptible(&read_mutex))
        return -ERESTARTSYS;

    /* 이벤트가 발생할 때까지 대기 */
    if (wait_event_interruptible(wq, READ_ONCE(has_event))) {
        mutex_unlock(&read_mutex);
        return -ERESTARTSYS;
    }

    /* 이벤트 복사 및 읽음 처리 */
    spin_lock_irqsave(&event_lock, flags);

    event = pending;
    has_event = 0;

    spin_unlock_irqrestore(&event_lock, flags);

    /* 사용자 공간으로 이벤트 전달 */
    if (copy_to_user(buf, &event, sizeof(event))) {
        mutex_unlock(&read_mutex);
        return -EFAULT;
    }

    mutex_unlock(&read_mutex);

    return sizeof(event);
}


/* 파일 연산 구조체 */
static const struct file_operations btn_fops = {
    .owner = THIS_MODULE,
    .read  = btn_read,
};


/* 디바이스 등록 */
static struct miscdevice btn_device = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = "button",
    .fops  = &btn_fops,
};


/* 모듈 초기화 */
static int __init button_init(void)
{
    int ret;
    u32 value;

    /* GPIO 메모리 매핑 */
    gpio_base = ioremap(GPIO_BASE, GPIO_SIZE);
    if (!gpio_base)
        return -ENOMEM;

    /* GPIO16을 출력으로 설정 */
    value = readl(gpio_base + GPFSEL1);
    value &= ~(0x7 << 18);
    value |= (0x1 << 18);
    writel(value, gpio_base + GPFSEL1);

    /* 흰색 LED 초기 상태: OFF */
    writel(1 << LED_W, gpio_base + GPCLR0);

    /* 일반 버튼 GPIO26 요청 */
    ret = gpio_request(BTN_IN, "button_input");
    if (ret)
        goto err_map;

    ret = gpio_direction_input(BTN_IN);
    if (ret)
        goto err_input;

    /* 학습 버튼 GPIO19 요청 */
    ret = gpio_request(BTN_LEARN, "button_learn");
    if (ret)
        goto err_input;

    ret = gpio_direction_input(BTN_LEARN);
    if (ret)
        goto err_learn;

    /* GPIO19, GPIO26 풀업 설정 */
    value = readl(gpio_base + GPPUPPDN1);

    /* GPIO19: bits 6~7, 01 = pull-up */
    value &= ~(0x3 << 6);
    value |= (0x1 << 6);

    /* GPIO26: bits 20~21, 01 = pull-up */
    value &= ~(0x3 << 20);
    value |= (0x1 << 20);

    writel(value, gpio_base + GPPUPPDN1);

    /* LED 타이머 초기화 */
    timer_setup(&led_timer, led_off, 0);

    /* 디바운스 초기값 설정 */
    last_in_j = jiffies - msecs_to_jiffies(DEBOUNCE_MS);
    last_lrn_j = jiffies - msecs_to_jiffies(DEBOUNCE_MS);

    /* 일반 버튼 IRQ 설정 */
    irq_in = gpio_to_irq(BTN_IN);
    if (irq_in < 0) {
        ret = irq_in;
        goto err_timer;
    }

    ret = request_irq(irq_in, input_isr,
                      IRQF_TRIGGER_FALLING,
                      "button_input", NULL);
    if (ret)
        goto err_timer;

    /* 학습 버튼 IRQ 설정 */
    irq_learn = gpio_to_irq(BTN_LEARN);
    if (irq_learn < 0) {
        ret = irq_learn;
        goto err_irq_in;
    }

    ret = request_irq(irq_learn, learn_isr,
                      IRQF_TRIGGER_FALLING,
                      "button_learn", NULL);
    if (ret)
        goto err_irq_in;

    /* /dev/button 등록 */
    ret = misc_register(&btn_device);
    if (ret)
        goto err_irq_learn;

    printk(KERN_INFO "button: loaded\n");

    return 0;


/* 초기화 실패 시 자원 정리 */
err_irq_learn:
    free_irq(irq_learn, NULL);

err_irq_in:
    free_irq(irq_in, NULL);

err_timer:
    stop_led_timer();

err_learn:
    gpio_free(BTN_LEARN);

err_input:
    gpio_free(BTN_IN);

err_map:
    iounmap(gpio_base);
    return ret;
}


/* 모듈 종료 */
static void __exit button_exit(void)
{
    /* 디바이스 등록 해제 */
    misc_deregister(&btn_device);

    /* 인터럽트 해제 */
    free_irq(irq_learn, NULL);
    free_irq(irq_in, NULL);

    /* 타이머 종료 */
    stop_led_timer();

    /* 흰색 LED 끄기 */
    writel(1 << LED_W, gpio_base + GPCLR0);

    /* GPIO 해제 */
    gpio_free(BTN_LEARN);
    gpio_free(BTN_IN);

    /* 메모리 매핑 해제 */
    iounmap(gpio_base);

    printk(KERN_INFO "button: unloaded\n");
}


module_init(button_init);
module_exit(button_exit);

MODULE_LICENSE("GPL");
