# 나를 알아보는 펫

버튼을 **자기만의 리듬으로 다섯 번** 두드리면, 저장해 둔 리듬과 비교해 **누구인지 알아맞히는** 장치이다.
사람마다 두드리는 간격의 **비율**이 다르다는 점을 이용한다 (keystroke dynamics).

```
두드림   톡 ‥ 톡 ‥‥‥ 톡 ‥ 톡 ‥‥ 톡
LCD      (^_^) DAEUN
LED      초록
```

- 아는 리듬 → **초록 LED** + 웃는 얼굴 + 이름
- 모르는 리듬 → **빨강 LED** + 갸웃하는 얼굴 + `WHO ARE YOU?`
- 학습 버튼을 누르고 리듬을 세 번 가르치면 그때부터 알아본다. 사람을 추가할 때 다시 컴파일할 필요가 없다.

2026 임베디드시스템 팀 프로젝트 · Raspberry Pi 4B · Linux 커널 모듈 3개 + Python 인식 프로그램

---

## 팀 구성

각자 **기능을 정확히 하나씩** 맡았으며, 기능이 **하나라도 빠지면 프로그램이 동작하지 않는다.**

| 담당 | 학번 | 이름 | 맡은 기능 | 파일 |
| --- | --- | --- | --- | --- |
| A | 202302049 | 김효진 | LCD1602 — `/dev/lcd` 드라이버, CGRAM 표정 | `drivers/lcd/lcd_pat.c` |
| B | 202302073 | 정다은 | 초록·빨강 상태 LED — `/dev/statusled` 드라이버, 인식 프로그램, 임계값 실험 | `drivers/statusled/statusled.c`, `app/` |
| C | 202402002 | 김혜원 | 버튼 2개 + 하양 LED — `/dev/button` 드라이버 (시간 측정) | `drivers/button/button.c` |

---

## 핵심 설계: 시간은 커널 인터럽트에서 잰다

버튼 간격은 보통 100~500ms이다. 사용자 공간(파이썬)에서 시각을 재면, 리눅스 스케줄러가 다른 프로그램에 CPU를 주는 동안 **수십 ms까지 들쭉날쭉한 지연**이 끼어든다. 그러면 같은 사람의 같은 리듬도 매번 다른 값이 된다.

따라서 버튼 드라이버가 **하강 에지 인터럽트 핸들러 안에서 `ktime_get()`으로** 누른 시각을 기록하고, 간격 4개를 **마이크로초** 단위로 계산해 넘긴다. 파이썬은 받은 값으로 계산만 한다.

> **측정은 커널, 판단은 애플리케이션.** 정확한 시간이 필요한 측정은 커널이 맡고, 바꾸기 쉬워야 하는 인식 알고리즘·임계값·학습 데이터는 애플리케이션이 맡는다.

---

## 시스템 구조

```
┌──────────────────────── 사용자 공간 ─────────────────────────┐
│  app/pet.py  — 비율 계산, 최근접 이웃 비교, 임계값 판정, 학습 저장        │
│    read() ↑ 20바이트         write() ↓ 1바이트      write() ↓ 32바이트   │
└────────┼─────────────────────────┼──────────────────────┼────────┘
    /dev/button              /dev/statusled            /dev/lcd           (misc_register)
┌────────┼─────────────────────────┼──────────────────────┼────────┐
│  button.ko                 statusled.ko              lcd_pat.ko           │ 커널
│  인터럽트 + ktime_get()      GPSET0 / GPCLR0           HD44780 4비트 통신   │
└────────┼─────────────────────────┼──────────────────────┼────────┘
   GPIO26·19 (입력, 풀업)      GPIO20·12 (출력)       GPIO27,22,25,24,23,18 (출력)
   GPIO16 (하양 LED)                                                        BCM2711 GPIO (0xFE200000)
```

### 동작 흐름

```
시작: 세 장치 열기 (하나라도 없으면 에러로 종료), patterns.json 읽기, LCD에 대기 화면
반복:
  /dev/button read()  ← 사건이 생길 때까지 블로킹
  type 1 (학습 버튼) → 터미널에서 이름 입력 → 리듬 3번 받아 비율로 저장 → patterns.json
  type 0 (리듬 5번) → 비율 계산 → 저장된 모든 샘플과 거리 → 가장 가까운 것
                      거리 < 임계값 : 초록 LED + 웃는 얼굴 + 이름
                      그 외          : 빨강 LED + 갸웃하는 얼굴 + WHO ARE YOU?
```

---

## 드라이버 인터페이스

| 장치 | 방향 | 크기 | 내용 | 크기가 틀리면 |
| --- | --- | --- | --- | --- |
| `/dev/button` | 읽기 | 20바이트 | `u32 type` (0 = 리듬 5번 완성, 1 = 학습 버튼) + `u32 gaps[4]` (간격, µs). 파이썬 `struct.unpack("<5I", ...)` | `-EINVAL` |
| `/dev/statusled` | 쓰기 | 1바이트 | bit0 = 초록, bit1 = 빨강 (`0x00` 끔, `0x01` 초록, `0x02` 빨강) | `-EINVAL` |
| `/dev/lcd` | 쓰기 | 32바이트 | 1행 16 + 2행 16. `0x00 0x01` 웃음, `0x02 0x03` 갸웃, `0x04 0x05` 잠 (CGRAM), 나머지 ASCII. 파이썬은 `latin-1`로 인코딩 | `-EINVAL` |
| `/dev/lcd` | ioctl | — | `_IO(0xBD, 0)` 화면 지우기 | `-ENOTTY` |

### 드라이버별 요약

- **button (C)** — gpiolib으로 입력·인터럽트를 등록하고(`gpio_to_irq`, `IRQF_TRIGGER_FALLING`), 풀업은 `GPPUPPDN1` 레지스터로 직접 켠다.
  - 인터럽트에서 하는 일: 디바운스 200ms → `ktime_get()` 기록 → 하양 LED 50ms(타이머로 끔) → 5번이 모이면 간격 4개 계산 → `wake_up_interruptible`
  - 2초 동안 다음 입력이 없으면 처음부터 다시 센다.
  - 인터럽트와 `read`가 함께 쓰는 데이터는 스핀락으로 보호한다.
- **statusled (B)** — `ioremap`한 GPIO 레지스터에서 GPFSEL의 **자기 3비트만** 바꿔 출력으로 만들고, `GPSET0`/`GPCLR0`으로 켜고 끈다.
- **lcd_pat (A)** — HD44780을 4비트 모드로 제어한다 (RS, E, D4~D7, RW는 GND).
  - `insmod` 때 LCD를 초기화하고, 표정 6칸을 CGRAM에 등록한다.
  - `write`로 받은 32바이트를 1행(`0x80`)과 2행(`0xC0`)에 쓴다.

세 드라이버가 GPFSEL1/2 레지스터를 나눠 쓰므로, 모두 **read-modify-write로 자기 비트만** 바꾸고 `rmmod` 때 되돌리지 않는다. (`docs/team_rules.md`)

---

## 인식 알고리즘 (`app/pet.py`)

1. **특징**: 간격 4개 ÷ 전체 합 = **비율** (합 = 1). 같은 리듬을 2배 느리게 쳐도 비율은 같다.
2. **비교**: 저장된 모든 샘플과 **유클리드 거리**를 재서 가장 가까운 샘플을 찾는다 (1-최근접 이웃).
   신경망 같은 모델을 훈련하지 않으며, **학습은 예시를 저장하는 것**이다.
3. **판정**: 가장 가까운 사람은 항상 존재하므로, 거리가 **임계값(`THRESHOLD`)보다 작을 때만** 인정한다.
4. **학습 데이터**: `app/patterns.json`. 형식은 `{"이름": [[비율 4개], ...]}`이고, 한 사람당 샘플 3개를 저장한다.

**임계값 결정** (`app/threshold_test.py`): 각자 여러 번(`SAMPLES = 10`) 학습한 뒤 실행하면 **같은 사람끼리의 최대 거리**와 **다른 사람과의 최소 거리**를 출력한다. 두 값 사이의 값을 임계값으로 쓴다.

라즈베리파이가 인터넷 없이 노트북과 직결되어 있으므로, 표준 라이브러리(`os`, `sys`, `json`, `struct`)만 사용한다.

---

## 하드웨어

Raspberry Pi 4B (BCM2711), GPIO 확장 보드, 브레드보드, LCD1602(HD44780), LED 3개 + 저항, 택트 스위치 2개, 가변저항(LCD 명암)

| 담당 | 연결 | GPIO | 물리 핀 |
| --- | --- | --- | --- |
| A | LCD RS / E | 27 / 22 | 13 / 15 |
| A | LCD D4 / D5 / D6 / D7 | 25 / 24 / 23 / 18 | 22 / 18 / 16 / 12 |
| B | 초록 LED / 빨강 LED | 20 / 12 | 38 / 32 |
| C | 입력 버튼 / 학습 버튼 | 26 / 19 | 37 / 35 |
| C | 하양 LED (누를 때마다 깜빡임) | 16 | 36 |

- 버튼은 내부 풀업을 쓰므로 GPIO와 GND 사이에 버튼만 연결한다 (외부 저항 없음).
- 자세한 배선과 체크리스트는 `docs/wiring.md`에 정리했다.

---

## 디렉터리 구조

```
.
├── README.md
├── drivers/
│   ├── button/      button.c, Makefile       (담당 C)
│   ├── lcd/         lcd_pat.c, Makefile      (담당 A)
│   └── statusled/   statusled.c, Makefile, README.md  (담당 B)
├── app/             (담당 B)
│   ├── pet.py            인식 프로그램
│   ├── fake_button.py    하드웨어 없이 테스트하는 가짜 장치 (--fake)
│   └── threshold_test.py 임계값 실험
├── tools/led_test.sh     LED 배선 테스트 (pinctrl)
└── docs/
    ├── team_rules.md     팀 공통 규칙 (레지스터, 공유 핀, 데이터 형식, 빌드)
    ├── wiring.md         배선도와 체크리스트
    └── ...               면담 준비·학습 자료
```

---

## 빌드와 실행

### 1. 드라이버 빌드 (우분투 VM에서 크로스 컴파일)

`KDIR`은 **라즈베리파이에 설치한 커널(6.18.52)을 빌드한 소스 트리**여야 한다. 다르면 `insmod`에서 `Invalid module format`이 발생한다.

```bash
for d in lcd statusled button; do
  make -C drivers/$d KDIR=~/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
done
file drivers/*/*.ko          # 모두 "ARM aarch64" 인지 확인
scp drivers/*/*.ko <사용자>@<라즈베리파이 IP>:pet/
scp -r app <사용자>@<라즈베리파이 IP>:pet/
```

### 2. 라즈베리파이에서 실행

```bash
cd ~/pet
sudo insmod lcd_pat.ko && sudo insmod statusled.ko && sudo insmod button.ko
dmesg | tail -n 5                                # lcd / statusled / button: loaded
ls -l /dev/button /dev/statusled /dev/lcd
sudo python3 app/pet.py
```

- **학습**: 학습 버튼 1번 → PC 터미널에 이름(영문·숫자, 10자 이내) 입력 → 입력 버튼으로 리듬 5번 × 3세트
- **인식**: 입력 버튼으로 리듬 5번 (간격은 0.25초 이상, 2초 이하)
- **종료**: `Ctrl+C` (LED를 끄고 LCD에 `BYE` 표시)
- **모듈 해제**: `sudo rmmod button statusled lcd_pat`

### 3. 하드웨어 없이 인식 로직 테스트

```bash
python3 app/pet.py --fake        # 간격 4개(ms)를 입력하거나 L(학습 버튼)
```

### 4. 드라이버 단독 테스트

```bash
printf '\x01' | sudo tee /dev/statusled > /dev/null                      # 초록
printf '\x02' | sudo tee /dev/statusled > /dev/null                      # 빨강
printf '%-16s%-16s' 'HELLO' 'LCD TEST' | sudo tee /dev/lcd > /dev/null    # LCD
sudo python3 -c "import struct;f=open('/dev/button','rb',buffering=0);print(struct.unpack('<5I',f.read(20)))"
```

마지막 명령은 버튼을 5번 치면 `(0, 간격1, 간격2, 간격3, 간격4)`를 마이크로초 단위로 출력한다.

---

## 개발 중 겪은 문제와 해결

| 문제 | 원인 | 해결 |
| --- | --- | --- |
| 빨강 LED가 GPIO21에서 켜지지 않음 | 같은 LED가 GPIO20에서는 켜짐 → 21번 핀 경로 문제 | GPIO12로 옮기고, 드라이버가 핀 번호로 GPFSEL 레지스터를 계산하도록 일반화 |
| 입력 버튼만 눌러도 학습 모드로 진입 | 두 버튼의 외부 저항이 같은 브레드보드 줄에 꽂혀 GPIO19와 26이 연결됨 (`pinctrl get 19,26`에서 둘 다 LOW) | 내부 풀업을 사용하므로 외부 저항 제거 |
| LCD에 아무것도 표시되지 않음 | 전원·명암(V0) 배선 | 배선 점검. 드라이버를 올리기 전에 1행의 네모 16개로 하드웨어를 먼저 확인 |
| 코드를 수정했는데 결과가 그대로 | 빌드용 VM 저장소가 GitHub와 갈라져 `git pull`이 실패했고, 이전 코드로 빌드됨 | GitHub 기준으로 동기화하고, 빌드한 `.ko` 안의 데이터로 새 버전인지 확인 |

---

## 개발 환경

| 항목 | 내용 |
| --- | --- |
| 보드 | Raspberry Pi 4 Model B (BCM2711) |
| 커널 | Linux 6.18.52 (수업에서 직접 빌드한 arm64 커널) |
| 빌드 | Ubuntu VM, `aarch64-linux-gnu-gcc` 크로스 컴파일 |
| 애플리케이션 | Python 3 (표준 라이브러리만 사용) |
| 저장소 | https://github.com/AtolCherryDoggy/2026_embeded_report |
