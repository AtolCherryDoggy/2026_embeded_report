/* button.c 에 버튼 2개와 led 하얀색을 같이 구현, 이미 LED를 다른곳에서 구현하고 있고 서로 연결되어있기때문*/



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

/* GPIO 설정 */
#define BTN_IN      (512 + 26) //입력 버튼
#define BTN_LEARN   (512 + 19) //학습 버튼
#define LED_W       16 //하얀색 LED
#define TAPS        5 //버튼 입력 개수

/* GPIO 레지스터 */
#define GPIO_BASE   0xFE200000 //gpio 레스스터 시작 주소
#define GPIO_SIZE   0xF4 //접근시 사용할 크기

#define GPFSEL1     0x04
#define GPSET0      0x1C
#define GPCLR0      0x28
#define GPPUPPDN1   0xE8

/* 이벤트 구조체: 총 20바이트 */
struct btn_event {
    u32 type;       /* 0: 일반 입력, 1: 학습 */
    u32 gaps[4];    /* 시간 간격(us) */
};

/* GPIO 레지스터 주소 */
static void __iomem *gpio_base;

/* 버튼 시간 기록 */
static ktime_t taps[TAPS]; //ktime_t 커널에서 시간을 표현 하는 자료형
static int tap_n = 0;

/* 디바운스 */
static unsigned long last_in_j;
static unsigned long last_lrn_j;
//여러번 눌리는 현상 방지

/* 이벤트 저장 */
static struct btn_event pending; //버튼 입력 결과 보관 
static int has_event = 0; // 저장되어있는지 확인 (0: 없음, 1: 있음)

static DEFINE_SPINLOCK(event_lock); //동시 수정 보호
static DEFINE_MUTEX(read_mutex); // 동시 읽는것 보호
static DECLARE_WAIT_QUEUE_HEAD(wq); // 기다리기

/* 하양 LED 타이머 */
static struct timer_list led_timer;

/* IRQ 번호 */
static int irq_in;
static int irq_learn;
//인터럽트 번호 저장


// ------------------------------------------------------------------------------------------------------------------------------

/* 하양 LED 켜기 */
static void led_on(void)
{
    writel(1 << LED_W, gpio_base + GPSET0);
}

/* 하양 LED 끄기 */
static void led_off(struct timer_list *t)
{
    writel(1 << LED_W, gpio_base + GPCLR0);
}


/* 입력 버튼 인터럽트 */
static irqreturn_t input_isr(int irq, void *dev)
{
    ktime_t now;
    unsigned long flags;
    int i;
    int completed = 0;

    spin_lock_irqsave(&event_lock, flags);

    /* 200ms 디바운스 */
    if (time_before(jiffies,
                    last_in_j + msecs_to_jiffies(200))) {
        spin_unlock_irqrestore(&event_lock, flags);
        return IRQ_HANDLED;
    }

    last_in_j = jiffies;

    /* 현재 시간 기록 */
    now = ktime_get();

    /* 이전 입력과 2초 이상 차이나면 초기화 */
    if (tap_n > 0 &&
        ktime_to_ms(ktime_sub(now, taps[tap_n - 1])) > 2000) {
        tap_n = 0;
    }

    /* 버튼 누른 시각 저장 */
    taps[tap_n] = now;
    tap_n++;

    /* 하양 LED 켜기 */
    led_on();

    /* 50ms 뒤 LED 끄기 */
    mod_timer(&led_timer,
              jiffies + msecs_to_jiffies(50));

    /* 5번 누르면 간격 계산 */
    if (tap_n == TAPS) {

        pending.type = 0;

        for (i = 0; i < TAPS - 1; i++) {
            pending.gaps[i] =
                (u32)ktime_to_us(
                    ktime_sub(taps[i + 1], taps[i])
                );
        }

        tap_n = 0;
        has_event = 1;
        completed = 1;
    }

    spin_unlock_irqrestore(&event_lock, flags);

    /* 5번 입력이 완성되면 대기 중인 프로세스 깨우기 */
    if (completed)
        wake_up_interruptible(&wq);

    return IRQ_HANDLED;
}


/* 학습 버튼 인터럽트 */
static irqreturn_t learn_isr(int irq, void *dev)
{
    unsigned long flags;

    spin_lock_irqsave(&event_lock, flags);

    /* 200ms 디바운스 */
    if (time_before(jiffies,
                    last_lrn_j + msecs_to_jiffies(200))) {
        spin_unlock_irqrestore(&event_lock, flags);
        return IRQ_HANDLED;
    }

    last_lrn_j = jiffies;

    /* 학습 이벤트 발생 */
    pending.type = 1;

    /* 기존 리듬 초기화 */
    tap_n = 0;

    has_event = 1;

    spin_unlock_irqrestore(&event_lock, flags);

    /* 파이썬 프로그램 깨우기 */
    wake_up_interruptible(&wq);

    return IRQ_HANDLED;
}


/* read 함수 */
static ssize_t btn_read(struct file *f,
                        char __user *buf,
                        size_t len,
                        loff_t *off)
{
    struct btn_event event;
    unsigned long flags;
    int ret;

    if (len < sizeof(struct btn_event))
        return -EINVAL;

    /* 여러 프로세스의 동시 read 방지 */
    if (mutex_lock_interruptible(&read_mutex))
        return -ERESTARTSYS;

    /* 이벤트가 생길 때까지 대기 */
    ret = wait_event_interruptible(wq,
                                   READ_ONCE(has_event));

    if (ret) {
        mutex_unlock(&read_mutex);
        return -ERESTARTSYS;
    }

    /* 이벤트 복사 */
    spin_lock_irqsave(&event_lock, flags);

    event = pending;
    has_event = 0;

    spin_unlock_irqrestore(&event_lock, flags);

    /* 사용자 공간으로 데이터 전달 */
    if (copy_to_user(buf, &event, sizeof(event))) {
        mutex_unlock(&read_mutex);
        return -EFAULT;
    }

    mutex_unlock(&read_mutex);

    return sizeof(event);
}










/* 파일 연산 */
static const struct file_operations btn_fops = {
    .owner = THIS_MODULE,
    .read = btn_read,
    .llseek = no_llseek,
};


/*파일 연산은 사용자 프로그램의 파일 관련 요청과 커널 드라이버의 함수를 연결해 주는 역할*/

/* 디바이스 등록 */
static struct miscdevice btn_device = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "button",
    .fops = &btn_fops,
};


/* 모듈 초기화 */
static int __init button_init(void)
{
    int ret;

    /* GPIO 레지스터 매핑 */
    gpio_base = ioremap(GPIO_BASE, GPIO_SIZE);

    if (!gpio_base)
        return -ENOMEM;

    /* GPIO16 출력 설정 */
    writel(
        (readl(gpio_base + GPFSEL1) & ~(0x7 << 18))
        | (0x1 << 18),
        gpio_base + GPFSEL1
    );

    /* GPIO16 LED 끄기 */
    writel(1 << LED_W, gpio_base + GPCLR0);

    /* GPIO26, GPIO19 입력 설정 */
    ret = gpio_request(BTN_IN, "btn_in");
    if (ret)
        goto err_map;

    ret = gpio_direction_input(BTN_IN);
    if (ret)
        goto err_input;

    ret = gpio_request(BTN_LEARN, "btn_learn");
    if (ret)
        goto err_input;

    ret = gpio_direction_input(BTN_LEARN);
    if (ret)
        goto err_learn;

    /* GPIO26, GPIO19 내부 풀업 설정 (BCM2711) */
    writel(
        (readl(gpio_base + GPPUPPDN1)
         & ~((0x3 << 20) | (0x3 << 6)))
        | (0x1 << 20) | (0x1 << 6),
        gpio_base + GPPUPPDN1
    );

    /* 첫 입력은 바로 허용 */
    last_in_j = jiffies - msecs_to_jiffies(200);
    last_lrn_j = jiffies - msecs_to_jiffies(200);

    /* 타이머 초기화 */
    timer_setup(&led_timer, led_off, 0);

    /* 입력 버튼 IRQ */
    irq_in = gpio_to_irq(BTN_IN);
    if (irq_in < 0) {
        ret = irq_in;
        goto err_learn;
    }

    ret = request_irq(
        irq_in,
        input_isr,
        IRQF_TRIGGER_FALLING,
        "btn_in",
        NULL
    );

    if (ret)
        goto err_learn;

    /* 학습 버튼 IRQ */
    irq_learn = gpio_to_irq(BTN_LEARN);
    if (irq_learn < 0) {
        ret = irq_learn;
        goto err_irq_in;
    }

    ret = request_irq(
        irq_learn,
        learn_isr,
        IRQF_TRIGGER_FALLING,
        "btn_learn",
        NULL
    );

    if (ret)
        goto err_irq_in;

    /* /dev/button 생성 */
    ret = misc_register(&btn_device);
    if (ret)
        goto err_irq_learn;

    printk(KERN_INFO "button driver loaded\n");

    return 0;


err_irq_learn:
    free_irq(irq_learn, NULL);

err_irq_in:
    free_irq(irq_in, NULL);
    del_timer_sync(&led_timer);

    iounmap(gpio_base);
    return ret;
}err_learn:
    gpio_free(BTN_LEARN);

err_input:
    gpio_free(BTN_IN);

err_map:



/* 모듈 종료 */
static void __exit button_exit(void)
{
    /* 인터럽트 먼저 해제 */
    misc_deregister(&btn_device);

    free_irq(irq_in, NULL);
    free_irq(irq_learn, NULL);

    /* 타이머 종료 */
    del_timer_sync(&led_timer);

    /* LED 끄기 */
    writel(1 << LED_W, gpio_base + GPCLR0);

    /* GPIO 해제 */
    gpio_free(BTN_IN);
    gpio_free(BTN_LEARN);

    /* 레지스터 매핑 해제 */
    iounmap(gpio_base);

    printk(KERN_INFO "button driver unloaded\n");
}

module_init(button_init);
module_exit(button_exit);

MODULE_LICENSE("GPL");
