# 팀 공통 규칙

세 드라이버(`button`, `statusled`, `lcd`)와 인식 프로그램이 서로 맞물려 돌아가려면 지켜야 할 약속입니다.
코드를 쓰기 전에 한 번 읽고, 바꿔야 할 게 생기면 팀에 먼저 알려 주세요.

> 🔶 표시는 **아직 팀이 정하지 않은 항목**입니다. 정해지면 이 문서를 고쳐 주세요.

---

## 1. 레지스터 접근 방식

| 항목 | 통일안 |
| --- | --- |
| 베이스 주소 | `GPIO_BASE 0xFE200000` (BCM2711) |
| 매핑 | `ioremap(GPIO_BASE, 0xF4)` → `void __iomem *gpio_base` |
| 읽기/쓰기 | **`readl()` / `writel()`** 사용. `*gpset0 = ...` 같은 포인터 직접 대입은 쓰지 않음 |
| 레지스터 이름 | 세 파일 모두 아래 이름 그대로 `#define` |

```c
#define GPIO_BASE   0xFE200000
#define GPIO_SIZE   0xF4

#define GPFSEL1     0x04
#define GPFSEL2     0x08
#define GPSET0      0x1C
#define GPCLR0      0x28
#define GPLEV0      0x34
#define GPPUPPDN1   0xE8
```

**왜 `readl`/`writel`인가:** I/O 메모리는 일반 메모리처럼 다루면 컴파일러 최적화나 접근 순서 때문에 문제가 생길 수 있어서, 커널이 제공하는 접근 함수를 쓴다.

---

## 2. 핀 번호 규칙

| 쓰는 곳 | 번호 | 예 |
| --- | --- | --- |
| 레지스터 직접 접근 (비트 위치) | BCM 번호 그대로 | `1 << 20` |
| gpiolib 함수 (`gpio_request`, `gpio_to_irq`) | **512 + BCM 번호** | `512 + 26` |

- **출력 핀(LED, LCD)** 은 레지스터로 직접 다룬다.
- **인터럽트가 필요한 입력 핀(버튼)** 만 gpiolib을 쓴다.
- 512를 더하는 이유: 이 커널에서 gpiolib의 전역 GPIO 번호가 512부터 시작한다.

---

## 3. ⚠️ 같은 레지스터를 나눠 쓰는 핀 지도

세 모듈이 같은 레지스터를 공유합니다. **팀 전원이 알아야 합니다.**

### GPFSEL1 (GPIO 10~19)

| GPIO | 용도 | 담당 | 비트 |
| --- | --- | --- | --- |
| 16 | 하양 LED | C | 18–20 |
| 18 | LCD D7 | A | 24–26 |
| 19 | 학습 버튼 | C | 27–29 |

### GPFSEL2 (GPIO 20~29)

| GPIO | 용도 | 담당 | 비트 |
| --- | --- | --- | --- |
| 20 | 초록 LED | B | 0–2 |
| 21 | 빨강 LED | B | 3–5 |
| 22 | LCD E | A | 6–8 |
| 23 | LCD D6 | A | 9–11 |
| 24 | LCD D5 | A | 12–14 |
| 25 | LCD D4 | A | 15–17 |
| 26 | 입력 버튼 | C | 18–20 |
| 27 | LCD RS | A | 21–23 |

비트 위치 공식: `(GPIO 번호 % 10) × 3`, 출력은 `001`.

### 공유 규칙

1. GPFSEL은 **자기 비트만 지우고 다시 쓴다.**
   ```c
   writel((readl(gpio_base + GPFSEL2) & ~(0x7 << n)) | (0x1 << n),
          gpio_base + GPFSEL2);
   ```
2. GPFSEL을 **통째로 덮어쓰거나, exit에서 0으로 초기화하지 않는다.** 다른 사람 핀 설정이 날아간다.
3. 핀을 켜고 끌 때는 **GPSET0 / GPCLR0만 쓴다.** 1을 쓴 비트만 동작하고 0은 무시되므로 다른 모듈의 핀을 건드리지 않는다.

---

## 4. 디바이스 등록

| 항목 | 통일안 |
| --- | --- |
| 등록 방식 | **`misc_register`** — `/dev` 파일이 자동으로 생기고 major 번호 관리가 필요 없음 |
| 장치 이름 | `button`, `statusled`, `lcd` → `/dev/button`, `/dev/statusled`, `/dev/lcd` |
| 모듈 파일 | `button.ko`, `statusled.ko`, `lcd.ko` |
| 권한 | root 전용, `sudo`로 실행 |

---

## 5. 데이터 형식과 반환값

| 장치 | 방향 | 크기 | 정상 반환 | 크기가 틀리면 |
| --- | --- | --- | --- | --- |
| `/dev/button` | read | 20바이트 (`u32` × 5, 리틀엔디언) | 20 | 20 미만이면 `-EINVAL` |
| `/dev/statusled` | write | 1바이트 (bit0 초록, bit1 빨강) | 1 | 0이면 `-EINVAL` |
| `/dev/lcd` | write | **정확히 32바이트** (1행 16 + 2행 16) | 32 | 32가 아니면 `-EINVAL` |
| `/dev/lcd` | ioctl | `_IO(0xBD, 0)` = 화면 지우기 | 0 | 모르는 명령이면 `-ENOTTY` |

### 버튼 이벤트 구조체

```c
struct btn_event {
    u32 type;      /* 0 = 리듬 다섯 번 완성, 1 = 학습 버튼 */
    u32 gaps[4];   /* 간격 4개, 마이크로초. type==0 일 때만 유효 */
};
```

파이썬: `struct.unpack("<5I", data)`

### 에러 코드

| 상황 | 반환 |
| --- | --- |
| 크기가 맞지 않음 | `-EINVAL` |
| 사용자 메모리 복사 실패 | `-EFAULT` |
| 기다리는 중 시그널(Ctrl+C) | `-ERESTARTSYS` |

### LCD 문자 코드

| 바이트 | 뜻 |
| --- | --- |
| `0x00 0x01` | 기쁜 얼굴 (두 칸) |
| `0x02 0x03` | 갸웃하는 얼굴 |
| `0x04 0x05` | 자는 얼굴 |
| 그 외 | ASCII |

파이썬은 **`latin-1`** 로 인코딩한다. LCD에 띄울 이름은 **영문 대문자, 최대 10자.**

---

## 6. 타이밍 상수

| 상수 | 값 | 사용처 | 상태 |
| --- | --- | --- | --- |
| `TAPS` | 5 | C 드라이버 + 파이썬 | 확정 — 바꾸면 양쪽 다 고쳐야 함 |
| 디바운스 | 200ms | C 드라이버 | 🔶 **미정** |
| 리듬 리셋 | 2000ms | C 드라이버 | 확정 |
| 하양 LED 켜짐 | 50ms | C 드라이버 | 확정 |

🔶 **디바운스:** 200ms보다 빠르게 두드리면 그 누름이 무시된다. 아래 중 하나를 정해야 한다.
- (가) 200ms 유지 + "리듬 간격은 250ms 이상으로 친다"를 시연 규칙으로
- (나) 디바운스를 50ms 정도로 줄인다 (C 드라이버 수정)

---

## 7. 빌드 환경

| 항목 | 통일안 |
| --- | --- |
| 커널 버전 | 🔶 **미정** — 라즈베리파이에서 `uname -r` 확인 후 여기에 적기: `________` |
| 크로스 컴파일 | `make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-` + 세 명 모두 같은 `KDIR` |
| 커널 API | 6.12 이상이면 `no_llseek` 사용 금지, 6.15 이상이면 `del_timer_sync` 대신 `timer_delete_sync` |
| 라이선스 | `MODULE_LICENSE("GPL")` 필수 |

세 모듈이 **같은 커널 헤더로 빌드되어야** `insmod`가 된다 (vermagic 일치).

---

## 8. 모듈 올리고 내리는 순서

```bash
# 올리기
sudo insmod lcd.ko
sudo insmod statusled.ko
sudo insmod button.ko
sudo python3 app/pet.py

# 내리기 (pet.py 종료 후)
sudo rmmod button
sudo rmmod statusled
sudo rmmod lcd
```

- `insmod`는 **한 번에 하나씩.** 여러 모듈이 동시에 GPFSEL을 고치지 않게 하기 위해서.
- 모듈을 올리거나 내릴 때 자기 핀은 **출력 LOW(꺼짐)** 로 둔다.

---

## 9. 로그 형식

`dmesg`에서 누구 메시지인지 바로 보이도록 모듈 이름을 앞에 붙인다.

```
button: loaded
statusled: loaded
lcd: loaded
```

---

## 10. 저장소 규칙

| 항목 | 규칙 |
| --- | --- |
| 폴더 | `drivers/button/`, `drivers/statusled/`, `drivers/lcd/` — 각 폴더에 `Makefile` |
| 커밋 범위 | **자기 폴더만 커밋.** 다른 사람 코드에서 문제를 찾으면 고치지 말고 알려 주기 |
| 올리지 않을 것 | `.o`, `.ko`, `.mod.c` 등 빌드 결과물 (`.gitignore`가 막아 줌) |
| 단독 테스트 | 각 폴더 `README.md`에 단독 테스트 명령 적기 (2차 면담용) |

---

## 면담 예상 질문

1. **세 모듈이 같은 GPFSEL 레지스터를 쓰는데 충돌은 어떻게 막았나?** → 3번
2. **왜 버튼은 gpiolib을 쓰고 LED는 레지스터를 직접 다루나?** → 2번
3. **왜 512를 더하나?** → 이 커널의 gpiolib 전역 번호가 512부터 시작
4. **왜 `readl`/`writel`을 쓰나?** → 1번
5. **크기가 틀린 데이터가 들어오면 드라이버는 어떻게 하나?** → 5번
