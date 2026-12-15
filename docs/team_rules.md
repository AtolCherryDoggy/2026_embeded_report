# 팀 공통 규칙

세 드라이버(`button`, `statusled`, `lcd`)와 인식 프로그램이 서로 맞물려 돌아가려면 지켜야 할 약속입니다.
코드를 쓰기 전에 한 번 읽고, 바꿔야 할 게 생기면 팀에 먼저 알려 주세요.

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

#define GPFSEL0     0x00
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
| 12 | 빨강 LED | B | 6–8 |
| 16 | 하양 LED | C | 18–20 |
| 18 | LCD D7 | A | 24–26 |
| 19 | 학습 버튼 | C | 27–29 |

### GPFSEL2 (GPIO 20~29)

| GPIO | 용도 | 담당 | 비트 |
| --- | --- | --- | --- |
| 20 | 초록 LED | B | 0–2 |
| 21 | (사용 안 함 — 빨강 LED가 켜지지 않아 GPIO 12로 옮김) | — | 3–5 |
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
| 모듈 파일 | `button.ko`, `statusled.ko`, `lcd_pat.ko` |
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
| 디바운스 | 200ms | C 드라이버 | 확정 |
| 리듬 리셋 | 2000ms | C 드라이버 | 확정 |
| 하양 LED 켜짐 | 50ms | C 드라이버 | 확정 |

**디바운스 200ms 유지 → 시연 규칙: 리듬의 모든 간격을 250ms 이상으로 친다.**
- 200ms보다 빠르게 두드리면 그 누름은 접점 튐으로 보고 무시된다.
- 디바운스를 줄이지 않은 이유: 버튼을 뗄 때 접점이 튀어서 한 번 더 세어질 위험이 커지기 때문.
- 임계값 실험과 학습도 이 규칙대로 친다. 리듬을 고를 때 "빠른 간격"도 250ms보다는 길게.

---

## 7. 빌드 환경

| 항목 | 통일안 |
| --- | --- |
| 커널 버전 | **6.18.52** (수업 때 자체 빌드한 커널, `-v8-…+` 접미사 포함) |
| 크로스 컴파일 | `make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-` + `KDIR`은 **라즈베리파이에 설치된 그 커널을 빌드한 소스 트리** (통합 담당 C의 우분투 VM) |
| 커널 API | 6.18이므로 **`no_llseek` 사용 금지**, **`del_timer_sync` 대신 `timer_delete_sync`** |
| 라이선스 | `MODULE_LICENSE("GPL")` 필수 |

세 모듈이 **라즈베리파이에서 돌고 있는 커널과 같은 소스 트리로 빌드되어야** `insmod`가 된다 (vermagic 일치).
커널을 각자 자체 빌드했다면 버전 문자열이 사람마다 다르므로, **반드시 라즈베리파이 주인(C)의 커널 트리로 빌드한다.**
다른 커널 트리로 빌드한 `.ko`는 `insmod` 때 `Invalid module format`으로 거부된다.

---

## 8. 모듈 올리고 내리는 순서

```bash
# 올리기
sudo insmod lcd_pat.ko
sudo insmod statusled.ko
sudo insmod button.ko
sudo python3 app/pet.py

# 내리기 (pet.py 종료 후)
sudo rmmod button
sudo rmmod statusled
sudo rmmod lcd_pat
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
| 단독 테스트 | 각 폴더 `README.md`에 단독 테스트 명령 적기 (3차 면담에서 단독 동작도 보여 줘야 함) |

---

## 11. 작업 흐름

라즈베리파이는 인터넷이 안 되므로, **통합 담당의 우분투 VM이 GitHub와 라즈베리파이 사이의 다리** 역할을 한다.

```
[A · B · C]   각자 컴퓨터에서 코드 작성 → GitHub에 push
                     │
[통합 담당]   우분투 VM: git pull → 드라이버 세 개 make (크로스 컴파일)
                     │
              scp로 .ko 파일과 app/ 폴더를 라즈베리파이로 복사
                     │
              라즈베리파이: insmod → 테스트 → sudo python3 app/pet.py
                     │
              결과(성공 / 에러 메시지)를 팀에 공유
```

| 항목 | 규칙 |
| --- | --- |
| 통합 담당 | **C** (라즈베리파이 보유, 버튼 드라이버 담당) |
| 우분투 VM | **받기 전용.** `git pull`만 하고 commit / push 하지 않는다 |
| 컴파일 에러 | 통합 담당이 에러 메시지를 그대로 복사해서 해당 담당자에게 전달 → 담당자가 고쳐서 다시 push |
| 하드웨어 테스트 부탁 | 각 담당자는 자기 폴더 `README.md`에 테스트 명령을 적어 둔다. 통합 담당은 그대로 실행하고 결과를 알려 준다 |
| 파이썬 | 라즈베리파이 없이 `--fake` 모드로 먼저 검증한 뒤 올린다 |

### 알아둘 점

- **각자 컴퓨터(Windows / Mac)에서는 커널 모듈을 컴파일할 수 없다.** 컴파일 에러는 통합 담당이 빌드할 때 처음 발견되므로, push 전에 코드를 한 번 더 읽어 본다.
- **3차 면담 전에 세 명이 한 번은 모인다.** 3차 면담은 각자 드라이버 단독 동작 + 완성품 시연 + 개인별 질의응답을 한 번에 본다 (2차는 일정이 밀려 확인만 함). 각자 자기 드라이버를 직접 `insmod`하고 테스트해 본다. 면담에서 "직접 돌려 봤나?"라는 질문이 나올 수 있다.

### 통합 담당이 매번 하는 일

```bash
# 우분투 VM
cd 2026_embeded_report
git pull

# KDIR = 라즈베리파이 커널을 빌드한 소스 폴더 (예: ~/linux). 빼먹으면 VM 자신의 PC용 커널로 빌드된다
make -C drivers/lcd       KDIR=~/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
make -C drivers/statusled KDIR=~/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
make -C drivers/button    KDIR=~/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
file drivers/*/*.ko       # 셋 다 "ARM aarch64" 로 나와야 한다

scp drivers/*/*.ko daeun@192.168.200.100:~/pet/
scp -r app         daeun@192.168.200.100:~/pet/
```

```bash
# 라즈베리파이 (8번 순서대로)
cd ~/pet
sudo insmod lcd_pat.ko
sudo insmod statusled.ko
sudo insmod button.ko
sudo python3 app/pet.py
```

`make` 명령은 각 폴더의 `Makefile`에 맞게 바뀔 수 있다. 접속 주소와 복사할 폴더(`~/pet/`)는 통합 담당 환경에 맞게 고친다.

---

## 면담 예상 질문

1. **세 모듈이 같은 GPFSEL 레지스터를 쓰는데 충돌은 어떻게 막았나?** → 3번
2. **왜 버튼은 gpiolib을 쓰고 LED는 레지스터를 직접 다루나?** → 2번
3. **왜 512를 더하나?** → 이 커널의 gpiolib 전역 번호가 512부터 시작
4. **왜 `readl`/`writel`을 쓰나?** → 1번
5. **크기가 틀린 데이터가 들어오면 드라이버는 어떻게 하나?** → 5번
