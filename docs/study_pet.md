# `app/pet.py` 깊게 공부하기 (담당 B)

파이썬을 많이 안 써 봤어도 따라올 수 있게, **줄 단위로** 설명합니다.
공부 순서: **1장 큰 그림 → 2장 줄별 설명 → 3장 숫자로 따라가기 → 5장 직접 해 보기 → 6장 스스로 점검**

---

## 1. 큰 그림 — 다섯 덩어리

| 줄 | 덩어리 | 한 줄 요약 |
| --- | --- | --- |
| 1–9 | 준비 | 도구(모듈)를 가져오고, 자주 바꿀 값(상수)을 맨 위에 둔다 |
| 11–27 | 장치 고르기 | 진짜 장치(`/dev/...`)를 쓸지, 가짜(`--fake`)를 쓸지 정하고 `read_event` / `light` / `show` 세 함수를 만든다 |
| 29–50 | 계산 함수 | 간격 → 비율, 두 비율 사이 거리, 가장 가까운 사람 찾기 |
| 52–82 | 인식과 학습 | 버튼 사건 하나를 처리한다 |
| 84–102 | 실행 | 저장된 데이터를 읽고 무한 반복. `Ctrl+C`로 끝낼 때 정리한다 |

**핵심 아이디어:** 프로그램의 나머지 부분은 `read_event()`, `light()`, `show()` 세 함수만 써요. 이 세 함수만 바꿔 끼우면 진짜 장치든 가짜 장치든 **같은 코드**가 그대로 돌아가요.

---

## 2. 줄별 설명

### 1–4줄: 설명과 import

```python
# pet.py — 나를 알아보는 펫 인식 프로그램 (담당 B)
# 실행: sudo python3 app/pet.py          (라즈베리파이, 실제 장치)
#       python3 app/pet.py --fake        (라즈베리파이 없이 터미널로 테스트)
import os, sys, json, struct
```

- `#`로 시작하는 줄은 **주석**이에요. 실행되지 않아요.
- `import`는 파이썬에 기본으로 들어 있는 도구 상자를 가져와요. **모두 표준 라이브러리**라서 라즈베리파이에 따로 설치할 필요가 없어요.

| 모듈 | 여기서 쓰는 곳 |
| --- | --- |
| `os` | 파일 경로 만들기(`os.path.join`), 파일이 있는지 확인(`os.path.exists`) |
| `sys` | 실행할 때 붙인 인자 보기(`sys.argv`) → `--fake`가 있는지 |
| `json` | `patterns.json` 읽고 쓰기 |
| `struct` | 버튼 드라이버가 보낸 **20바이트**를 숫자 5개로 풀기 |

### 6–9줄: 상수

```python
THRESHOLD = 0.15
SAMPLES = 3
DB_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "patterns.json")
HAPPY, HUH, SLEEP = "\x00\x01", "\x02\x03", "\x04\x05"
```

- 이름을 **대문자**로 쓰는 건 "프로그램 도중에 바꾸지 않는 값"이라는 파이썬 관례예요. 실험하면서 자주 바꿀 값이라 **맨 위에** 모았어요.
- `THRESHOLD`: 이 거리보다 가까워야 "아는 사람"으로 인정해요. 지금 값은 임시값이에요.
- `SAMPLES`: 학습할 때 한 사람에게 리듬을 몇 번 받을지 정해요.
- `DB_PATH`: `patterns.json`의 위치예요. 안쪽부터 읽어요.
  - `__file__` = 지금 실행 중인 파일(`pet.py`)의 경로
  - `os.path.abspath(...)` = 절대 경로로 바꿈 → 예: `/home/kim0908/pet/app/pet.py`
  - `os.path.dirname(...)` = 폴더 부분만 → `/home/kim0908/pet/app`
  - `os.path.join(..., "patterns.json")` = `/home/kim0908/pet/app/patterns.json`
  - 👉 **어느 폴더에서 실행하든** 항상 `pet.py` 옆의 `patterns.json`을 써요.
- `HAPPY, HUH, SLEEP = ...`: 변수 세 개에 한꺼번에 값을 넣는 문법이에요.
  - `"\x00\x01"`은 **글자 코드가 0인 글자와 1인 글자**, 이렇게 두 글자짜리 문자열이에요. 화면에 보이는 글자가 아니라, LCD에 보내면 CGRAM 0번·1번 칸(웃는 얼굴 왼쪽·오른쪽)이 나와요.

### 11–12줄: 가짜 모드

```python
if "--fake" in sys.argv:
    from fake_button import read_event, light, show
```

- `sys.argv`는 실행할 때 쓴 단어들의 리스트예요.
  - `python3 app/pet.py --fake` → `["app/pet.py", "--fake"]`
- `"--fake" in 리스트` → 리스트 안에 있으면 `True`예요.
- 그러면 `fake_button.py`에서 세 함수를 가져와요. 터미널로 입력받고 터미널에 출력하는 가짜 함수들이에요.

### 13–17줄: 진짜 장치 열기

```python
else:
    btn = open("/dev/button", "rb", buffering=0)
    led = open("/dev/statusled", "wb", buffering=0)
    lcd = open("/dev/lcd", "wb", buffering=0)
```

- 리눅스에서는 장치도 **파일**이에요. 드라이버가 `misc_register`로 만든 `/dev/...`를 보통 파일처럼 열어요.
- `"rb"` = 읽기(read) + 바이너리, `"wb"` = 쓰기(write) + 바이너리. 글자가 아니라 **바이트**를 주고받으니까 바이너리 모드예요.
- **`buffering=0`이 중요해요.** 파이썬은 원래 효율을 위해 데이터를 모아 뒀다가 한꺼번에 보내요. 그러면 LED 1바이트가 바로 안 가거나, LCD 32바이트가 다른 데이터와 합쳐져서 갈 수 있어요. `0`으로 하면 `write` 한 번이 그대로 **드라이버 호출 한 번**이 돼요.
- 장치가 하나라도 없으면 여기서 `FileNotFoundError`로 멈춰요. "기능 하나라도 빠지면 동작하지 않는다"는 요구사항을 여기서 지켜요.

### 19–20줄: 버튼 읽기

```python
    def read_event():
        return struct.unpack("<5I", btn.read(20))
```

- `def 이름():` = 함수 만들기. `else:` 안에 들여쓰기되어 있으니 **진짜 장치일 때만** 만들어져요.
- `btn.read(20)` → 드라이버의 `btn_read()`가 불려요. **사건이 생길 때까지 여기서 멈춰서 기다려요** (블로킹). 그동안 CPU를 쓰지 않아요.
- 돌아온 20바이트 예: `00 00 00 00  e0 93 04 00  20 a1 07 00 ...`
- `struct.unpack("<5I", ...)`가 이걸 숫자로 바꿔요.
  - `<` = 리틀엔디언 (작은 자리 바이트가 앞). 라즈베리파이(ARM)의 바이트 순서예요.
  - `5I` = 4바이트 부호 없는 정수 5개
  - 결과: `(0, 300000, 500000, 300000, 400000)` → **튜플**(바꿀 수 없는 리스트)
  - 첫 번째 = type (0 리듬, 1 학습 버튼), 나머지 4개 = 간격(**마이크로초**)

### 22–23줄: LED

```python
    def light(value):
        led.write(bytes([value]))
```

- `bytes([1])` → 1바이트 `0x01`. `[value]`처럼 리스트에 넣는 이유는 `bytes(1)`이라고 쓰면 "0으로 채운 1바이트"라는 다른 뜻이 되기 때문이에요.
- 드라이버가 bit0 → 초록, bit1 → 빨강으로 해석해요. 0 끔, 1 초록, 2 빨강.

### 25–27줄: LCD

```python
    def show(line1, line2=""):
        text = line1.ljust(16)[:16] + line2.ljust(16)[:16]
        lcd.write(text.encode("latin-1"))
```

- `line2=""` = **기본값**. `show("READY")`처럼 하나만 주면 2행은 빈 줄이에요.
- `ljust(16)` = 오른쪽을 공백으로 채워 16글자로. `"READY"` → `"READY           "`
- `[:16]` = 앞에서 16글자만 자르기. 16자보다 길면 잘라요. (**슬라이싱**)
- 둘을 합쳐서 **항상 정확히 32글자**가 돼요. 이전 화면의 글자도 공백으로 덮이니 따로 화면을 지울 필요가 없어요.
- `encode("latin-1")` = 문자열 → 바이트. 글자 1개가 항상 1바이트라서 32글자 = **32바이트**예요. 드라이버가 정확히 32바이트만 받으니까 꼭 필요해요.

### 29–35줄: 비율로 바꾸기

```python
def to_ratio(gaps):
    total = sum(gaps)
    ratio = []
    for g in gaps:
        ratio.append(g / total)
    return ratio
```

- `sum(gaps)` = 네 간격의 합 (리듬 전체 길이)
- `ratio = []` = 빈 리스트 → `for`로 하나씩 꺼내 `g / total`을 `append`(뒤에 붙이기)
- 예: `(300000, 500000, 300000, 400000)` → 합 1500000 → `[0.2, 0.333, 0.2, 0.267]`
- **왜?** 같은 리듬을 **2배 느리게** 쳐도 `(600000, 1000000, 600000, 800000)` → 비율은 똑같이 `[0.2, 0.333, 0.2, 0.267]`이에요. 속도는 지우고 **리듬의 모양**만 남겨요.
- 비율 4개를 더하면 항상 1이에요.

### 37–41줄: 거리

```python
def distance(a, b):
    total = 0
    for i in range(len(a)):
        total += (a[i] - b[i]) ** 2
    return total ** 0.5
```

- `range(len(a))` = `0, 1, 2, 3` (a의 길이가 4니까)
- 같은 자리끼리 빼서 **제곱**(`** 2`)해 더하고, 마지막에 **제곱근**(`** 0.5`)을 구해요 → 유클리드 거리
  - 수학식: √((a₀−b₀)² + (a₁−b₁)² + (a₂−b₂)² + (a₃−b₃)²)
- 제곱하는 이유: 빼면 음수가 나올 수 있는데, 제곱하면 다 양수가 돼요. 큰 차이일수록 더 크게 반영돼요.
- 0이면 완전히 같은 리듬이에요. 비율끼리라 최대값은 √2 ≈ 1.41이에요.

### 43–50줄: 가장 가까운 사람

```python
def find_nearest(ratio, db):
    best_name, best_dist = None, 999.0
    for name in db:
        for sample in db[name]:
            d = distance(ratio, sample)
            if d < best_dist:
                best_name, best_dist = name, d
    return best_name, best_dist
```

- `db` = **딕셔너리**. `{"DAEUN": [[...], [...], [...]], "MINJI": [[...]]}`
  - `for name in db` → 이름(키)을 하나씩
  - `db[name]` → 그 사람의 샘플 리스트
- **이중 반복**: 모든 사람의 모든 샘플과 거리를 재요.
- `best_dist = 999.0`으로 시작 → 처음 잰 거리는 무조건 더 작으니까 바로 바뀌어요. 지금까지 본 것 중 가장 작은 것만 기억해요 (최솟값 찾기).
- `None` = "아직 없음". 저장된 사람이 0명이면 `(None, 999.0)`이 돌아가요.
- 두 값을 한 번에 `return`하면 튜플로 돌아가요 → `name, d = find_nearest(...)`처럼 나눠 받아요.

### 52–61줄: 인식

```python
def recognize(db, gaps):
    name, d = find_nearest(to_ratio(gaps), db)
    print("가장 가까운 사람:", name, "거리 %.3f" % d)
    if name is not None and d < THRESHOLD:
        light(1)
        show(HAPPY + " " + name, "dist %.3f" % d)
    else:
        light(2)
        show(HUH + " WHO ARE YOU?")
```

- `"%.3f" % d` = 소수점 아래 3자리 문자열로. `0.0213...` → `"0.021"`
- `print`는 **터미널**에 나와요 (LCD 아님). 임계값을 정할 때 이 숫자를 기록해요.
- 조건 두 개를 `and`로:
  - `name is not None` → 저장된 사람이 있고
  - `d < THRESHOLD` → 충분히 가까울 때
- **가장 가까운 사람은 항상 있어요.** 그래서 임계값이 없으면 처음 보는 사람도 누군가로 인식돼요.
- 성공: `light(1)` 초록 + `HAPPY + " " + name` → LCD 1행 `(^_^) DAEUN`, 2행 `dist 0.021`
- 실패: `light(2)` 빨강 + 갸웃 얼굴 + `WHO ARE YOU?`

### 63–82줄: 학습

```python
def learn(db):
    light(0)
    show(HUH + " LEARN MODE", "type name on PC")
    name = input("이름 (영문/숫자, 최대 10자): ").strip().upper()[:10]
```

- `input(...)` = 터미널에서 한 줄 입력받기 (엔터까지 기다림)
- 이어 붙인 메서드는 왼쪽부터 차례로 적용돼요 (**메서드 체이닝**).
  - `.strip()` = 앞뒤 공백 제거 → `.upper()` = 대문자로 → `[:10]` = 10자까지
  - `" daeun "` → `"DAEUN"`
- 10자로 자르는 이유: LCD 1행 16칸 = 표정 2칸 + 공백 1칸 + 이름 → 이름은 13칸까지 들어가요. 여유 있게 10자로 정했어요.

```python
    if not (name.isascii() and name.isalnum()):
        print("영문이나 숫자만 쓸 수 있어요. 취소합니다.")
        show(SLEEP + " READY")
        return
```

- `isascii()` = 전부 영어 기본 글자인지, `isalnum()` = 글자나 숫자로만 되어 있는지 (빈 문자열이면 `False`)
- LCD는 한글을 못 띄우고, latin-1로도 인코딩이 안 돼요. 그래서 여기서 막아요.
- `return` = 함수를 여기서 끝내고 돌아가요 → `main`의 반복으로 복귀해요.

```python
    samples = []
    while len(samples) < SAMPLES:
        show(HUH + " LEARN", name + " " + str(len(samples) + 1) + "/" + str(SAMPLES))
        event = read_event()
        if event[0] == 1:
            show(SLEEP + " CANCELED")
            return
        samples.append(to_ratio(event[1:]))
```

- `while 조건:` = 조건이 참인 동안 반복. 샘플이 3개 모일 때까지.
- `str(...)` = 숫자 → 문자열. 문자열끼리만 `+`로 이을 수 있어요. LCD 2행 예: `DAEUN 1/3`
- `event[0]` = type, `event[1:]` = **1번부터 끝까지** = 간격 4개 (슬라이싱)
- 학습 중에 학습 버튼(type 1)을 누르면 **취소**해요. 저장하지 않고 돌아가요.

```python
    db[name] = samples
    with open(DB_PATH, "w") as f:
        json.dump(db, f, indent=2)
    show(HAPPY + " SAVED", name)
```

- `db[name] = samples` = 딕셔너리에 넣기. **같은 이름이 있으면 덮어써요** (다시 가르치기).
- `with open(...) as f:` = 파일을 열고, 블록이 끝나면 **자동으로 닫아요.**
- `json.dump(db, f, indent=2)` = 딕셔너리를 JSON 글자로 바꿔 파일에 써요. `indent=2`는 사람이 읽기 좋게 줄을 바꿔 줘요.
- 메모리(`db`)와 파일(`patterns.json`)을 **둘 다** 갱신해요. 그래서 다음 인식부터 바로 쓰이고, 껐다 켜도 남아요.

### 84–96줄: main

```python
def main():
    db = {}
    if os.path.exists(DB_PATH):
        with open(DB_PATH) as f:
            db = json.load(f)
    light(0)
    show(SLEEP + " READY", "tap 5 times")
    while True:
        event = read_event()
        if event[0] == 1:
            learn(db)
        else:
            recognize(db, event[1:])
```

- 처음 실행하면 파일이 없으니 빈 딕셔너리 `{}`로 시작해요.
- `json.load(f)` = 파일의 JSON → 딕셔너리
- `while True:` = **끝없이 반복**해요. 사건을 기다림 → 처리 → 다시 기다림. 끝내는 방법은 `Ctrl+C`예요.
- `db`를 `learn`에 넘기면 `learn` 안에서 바꾼 내용이 `main`의 `db`에도 그대로 보여요. 딕셔너리는 **같은 것을 가리키기** 때문이에요 (복사본이 아님).

### 98–102줄: 끝낼 때

```python
try:
    main()
except (KeyboardInterrupt, EOFError):
    light(0)
    show(SLEEP + " BYE")
```

- `try:` 안에서 에러가 나면 `except`로 가요.
- `KeyboardInterrupt` = `Ctrl+C`. `EOFError` = 이름 입력 중 `Ctrl+D`.
- `read()`에서 기다리던 중에 `Ctrl+C`를 누르면, 드라이버가 `-ERESTARTSYS`를 돌려주고 파이썬에서는 `KeyboardInterrupt`가 돼요.
- LED를 끄고 `BYE`를 띄우고 끝나요. 장치가 켜진 채로 남지 않게 정리하는 거예요.
- 다른 에러(예: 장치 없음)는 일부러 안 잡아요. 그래야 **무엇이 문제인지** 에러 메시지가 그대로 보여요.

---

## 3. 숫자로 따라가 보기

`patterns.json`에 이렇게 저장되어 있다고 해요. 숫자는 실제로 계산한 값이에요.

| 이름 | 샘플 (비율) |
| --- | --- |
| DAEUN | `[0.200, 0.333, 0.200, 0.267]` |
| DAEUN | `[0.213, 0.320, 0.207, 0.260]` |
| DAEUN | `[0.193, 0.347, 0.187, 0.273]` |
| MINJI | `[0.333, 0.167, 0.333, 0.167]` |

### 경우 1: DAEUN이 평소 리듬을 2배 느리게 침

1. 드라이버 → `(0, 600000, 1000000, 600000, 800000)`
2. `event[0] == 0` → `recognize(db, (600000, 1000000, 600000, 800000))`
3. `to_ratio` → 합 3000000 → `[0.200, 0.333, 0.200, 0.267]` (속도가 달라도 비율은 같음!)
4. 거리: DAEUN 샘플들과 **0.000, 0.021, 0.021**, MINJI와 **0.271**
5. 가장 가까운 것: `DAEUN, 0.000` → `0.000 < 0.15` → **초록 + `(^_^) DAEUN`**

### 경우 2: 누군가 똑같은 간격으로 `400 400 400 400` ms를 침

1. 비율 `[0.25, 0.25, 0.25, 0.25]`
2. 거리: DAEUN과 **0.111, 0.091, 0.131**, MINJI와 **0.167**
3. 가장 가까운 것: `DAEUN, 0.091` → `0.091 < 0.15` → **DAEUN으로 인식돼요!**

👉 DAEUN 리듬과 꽤 다른데도 통과했어요. **임계값 0.15가 너무 넉넉하다**는 뜻이에요. 그래서 `threshold_test.py`로 실제 팀원들의 데이터를 재서 임계값을 정해야 해요. 면담에서 "임계값은 어떻게 정했나요?"에 이 예시로 답할 수 있어요.

---

## 4. 이 파일에 나오는 파이썬 문법 모음

| 문법 | 예 | 뜻 |
| --- | --- | --- |
| 주석 | `# ...` | 실행 안 됨 |
| 리스트 | `[0.2, 0.3]`, `.append(x)` | 순서 있는 묶음, 뒤에 추가 |
| 튜플 | `(0, 300000, ...)` | 바꿀 수 없는 리스트 |
| 딕셔너리 | `{"DAEUN": [...]}`, `db[name]` | 이름(키) → 값 |
| 인덱스 | `event[0]` | 0번째 (맨 앞) |
| 슬라이싱 | `event[1:]`, `text[:16]` | 1번부터 끝까지 / 앞에서 16개 |
| 함수 | `def f(a, b=""):` / `return` | 기본값 있는 인자, 결과 돌려주기 |
| 여러 값 한 번에 | `a, b = 1, 2` | 튜플로 묶었다가 풀기 |
| 조건 | `if ... and ...:` / `else:` / `not` | |
| 반복 | `for x in 리스트:` / `while 조건:` / `while True:` | |
| `None` | `best_name = None` | "아직 없음" |
| 문자열 포맷 | `"%.3f" % d` | 소수점 3자리 |
| 문자열 메서드 | `.strip()` `.upper()` `.ljust(16)` `.isascii()` `.isalnum()` `.encode()` | |
| 파일 | `with open(path, "w") as f:` | 끝나면 자동으로 닫힘 |
| 예외 | `try:` / `except (A, B):` | 에러가 나면 처리 |
| 거듭제곱 | `x ** 2`, `x ** 0.5` | 제곱, 제곱근 |

---

## 5. 직접 해 보기 (자기 컴퓨터에서, 라즈베리파이 없이)

저장소 폴더에서 실행해요.
```bash
python3 app/pet.py --fake
```
`[버튼]` 줄에 **간격 4개(ms)**를 띄어 쓰거나, `L`(학습 버튼)을 입력해요.

| 실험 | 입력 | 확인할 것 |
| --- | --- | --- |
| 1. 아무도 없을 때 인식 | `300 500 300 400` | `None 거리 999.000`, `[LED] 빨강` |
| 2. 학습 | `L` → 이름 `daeun` → `300 500 300 400` → `310 490 300 410` → `290 510 310 390` | `[LCD] (^_^) SAVED` |
| 3. 같은 리듬 | `300 500 300 400` | 거리가 0에 가깝고 `[LED] 초록` |
| 4. 2배 느리게 | `600 1000 600 800` | 거리가 그대로 작음 (비율이라서) |
| 5. 전혀 다른 리듬 | `500 250 500 250` | 거리가 크고 `[LED] 빨강` |
| 6. 한글 이름 | `L` → `다은` | 취소 메시지 |
| 7. 학습 중 취소 | `L` → `test` → `L` | `CANCELED` |
| 8. 저장 파일 보기 | (끝낸 뒤) | `app/patterns.json`을 열어 비율이 저장된 모양 보기 |

`Ctrl+C`로 끝내요. 실험이 끝나면 `app/patterns.json`을 지워서 깨끗하게 하세요.

### 한 단계 더: 코드를 살짝 바꿔 보기 (공부용, 끝나면 되돌리기)

- `THRESHOLD`를 `0.05`로 → 실험 3은 통과하고 경우 2(`400 400 400 400`)는 거절되는지 보기
- `recognize`의 `print` 아래에 `print(to_ratio(gaps))`를 추가 → 비율이 어떻게 나오는지 보기
- `SAMPLES`를 `1`로 → 학습이 한 번에 끝나는지 보기

---

## 6. 스스로 점검 (답을 가리고 말로 설명해 보기)

1. `read_event()`는 왜 20을 읽나? `"<5I"`의 각 글자는 무슨 뜻인가?
   > 드라이버 구조체가 `u32` 5개 = 20바이트. `<` 리틀엔디언, `5` 5개, `I` 4바이트 부호 없는 정수
2. `buffering=0`을 빼면 무슨 일이 생길 수 있나?
   > 파이썬이 데이터를 모아 두었다가 보내서, LED가 바로 안 바뀌거나 LCD에 32바이트가 아닌 덩어리가 갈 수 있다
3. `show("READY")`가 LCD에 실제로 보내는 바이트 수는?
   > 32. 1행은 16자로 채우고, 2행은 빈 문자열을 공백 16자로 채운다
4. 간격 `(200, 400, 200, 200)` ms의 비율은?
   > 합 1000 → `[0.2, 0.4, 0.2, 0.2]`
5. 저장된 사람이 없을 때 인식하면 어떻게 되나?
   > `find_nearest`가 `(None, 999.0)`을 돌려줌 → `name is not None`이 거짓 → 빨강 + WHO ARE YOU?
6. 같은 이름으로 다시 학습하면?
   > `db[name] = samples`로 그 사람의 샘플이 새것으로 덮어써진다
7. `learn` 안에서 바꾼 `db`가 `main`에도 반영되는 이유는?
   > 딕셔너리는 복사되지 않고 같은 것을 가리키기 때문
8. 시간은 어디서 재나? 파이썬에 `time`이 없는 이유는?
   > 커널 인터럽트에서 `ktime_get()`. 파이썬은 받은 숫자로 계산만 한다. 파이썬에서 재면 스케줄러 지연 때문에 간격이 흔들린다
9. `Ctrl+C`를 누르면 무슨 순서로 끝나나?
   > `read()` 대기 중 시그널 → 드라이버가 `-ERESTARTSYS` → 파이썬 `KeyboardInterrupt` → `except`에서 LED 끄고 BYE
10. 장치 하나를 빼고(`rmmod statusled`) 실행하면?
    > `open("/dev/statusled")`에서 `FileNotFoundError`로 멈춘다 (기능 하나라도 빠지면 동작 안 함)
