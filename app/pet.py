# pet.py — 나를 알아보는 펫 인식 프로그램 (담당 B)
# 실행: sudo python3 app/pet.py          (라즈베리파이, 실제 장치)
#       python3 app/pet.py --fake        (라즈베리파이 없이 터미널로 테스트)
import os, sys, json, struct

THRESHOLD = 0.15    # 임계값: threshold_test.py 실험 결과로 정한다
SAMPLES = 3         # 한 사람당 저장할 샘플 수 (임계값 실험할 때는 10)
DB_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "patterns.json")
HAPPY, HUH, SLEEP = "\x00\x01", "\x02\x03", "\x04\x05"   # LCD CGRAM 표정 (각 2칸)

if "--fake" in sys.argv:
    from fake_button import read_event, light, show
else:
    # 장치가 하나라도 없으면 여기서 에러로 멈춘다 (기능 하나라도 빠지면 동작 안 함)
    btn = open("/dev/button", "rb", buffering=0)
    led = open("/dev/statusled", "wb", buffering=0)
    lcd = open("/dev/lcd", "wb", buffering=0)

    def read_event():               # 사건이 생길 때까지 여기서 멈춰 기다린다
        return struct.unpack("<5I", btn.read(20))   # (type, 간격1, 간격2, 간격3, 간격4)

    def light(value):               # 0 끔, 1 초록, 2 빨강
        led.write(bytes([value]))

    def show(line1, line2=""):      # LCD는 정확히 32바이트만 받는다
        text = line1.ljust(16)[:16] + line2.ljust(16)[:16]
        lcd.write(text.encode("latin-1"))   # latin-1: 글자 1개 = 1바이트 → 정확히 32바이트

def to_ratio(gaps):
    # 같은 사람도 빠르게/느리게 치므로 전체 길이로 나눠 리듬의 '모양'만 남긴다
    total = sum(gaps)
    ratio = []
    for g in gaps:
        ratio.append(g / total)
    return ratio

def distance(a, b):                 # 유클리드 거리
    total = 0
    for i in range(len(a)):
        total += (a[i] - b[i]) ** 2
    return total ** 0.5

def find_nearest(ratio, db):        # 저장된 모든 샘플 중 가장 가까운 것
    best_name, best_dist = None, 999.0
    for name in db:
        for sample in db[name]:
            d = distance(ratio, sample)
            if d < best_dist:
                best_name, best_dist = name, d
    return best_name, best_dist

def recognize(db, gaps):
    name, d = find_nearest(to_ratio(gaps), db)
    print("가장 가까운 사람:", name, "거리 %.3f" % d)
    # 가장 가까운 사람은 항상 있으므로, 충분히 가까울 때만 인정한다
    if name is not None and d < THRESHOLD:
        light(1)
        show(HAPPY + " " + name, "dist %.3f" % d)
    else:
        light(2)
        show(HUH + " WHO ARE YOU?")

def learn(db):
    light(0)
    show(HUH + " LEARN MODE", "type name on PC")
    name = input("이름 (영문/숫자, 최대 10자): ").strip().upper()[:10]
    if not (name.isascii() and name.isalnum()):   # LCD는 한글을 못 띄운다
        print("영문이나 숫자만 쓸 수 있어요. 취소합니다.")
        show(SLEEP + " READY")
        return
    samples = []
    while len(samples) < SAMPLES:   # 한 번 이상하게 쳐도 흔들리지 않게 여러 번 받는다
        show(HUH + " LEARN", name + " " + str(len(samples) + 1) + "/" + str(SAMPLES))
        event = read_event()
        if event[0] == 1:           # 학습 버튼을 다시 누르면 취소
            show(SLEEP + " CANCELED")
            return
        samples.append(to_ratio(event[1:]))
    db[name] = samples              # 같은 이름이면 덮어쓴다 (다시 가르치기)
    with open(DB_PATH, "w") as f:
        json.dump(db, f, indent=2)
    show(HAPPY + " SAVED", name)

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

try:
    main()
except (KeyboardInterrupt, EOFError):   # Ctrl+C(또는 Ctrl+D)로 끝낼 때 LED와 화면 정리
    light(0)
    show(SLEEP + " BYE")
