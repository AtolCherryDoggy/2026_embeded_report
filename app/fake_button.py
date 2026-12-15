# fake_button.py — 라즈베리파이 없이 pet.py 를 시험하는 가짜 장치
# 사용: python3 app/pet.py --fake
#
# 간격은 키보드로 숫자를 직접 넣는다.
# 파이썬에서 엔터 타이밍을 재는 방식은 일부러 쓰지 않았다 —
# 실제 프로그램은 시간을 커널에서 재고, 파이썬은 받은 숫자로 계산만 하기 때문.

FACES = {"\x00\x01": "(^_^)", "\x02\x03": "(?_?)", "\x04\x05": "(-_-)"}
COLORS = ["끔", "초록", "빨강", "초록+빨강"]

def read_event():
    # /dev/button 처럼 (type, 간격1, 간격2, 간격3, 간격4) 를 돌려준다
    while True:
        text = input("\n[버튼] 간격 4개(ms, 예: 300 500 300 400) 또는 L(학습 버튼): ").strip()
        if text.upper() == "L":
            return (1, 0, 0, 0, 0)
        parts = text.split()
        if len(parts) == 4 and all(p.isdigit() and int(p) > 0 for p in parts):
            return (0,) + tuple(int(p) * 1000 for p in parts)   # ms → 마이크로초
        print("숫자 4개(0보다 큰 ms)를 띄어 쓰거나 L 을 입력하세요.")

def light(value):
    print("[LED]", COLORS[value])

def show(line1, line2=""):
    # 실제 LCD처럼 16칸으로 맞춘 뒤, 표정 바이트만 글자 얼굴로 바꿔 보여 준다
    rows = [line1.ljust(16)[:16], line2.ljust(16)[:16]]
    for row in rows:
        for code, face in FACES.items():
            row = row.replace(code, face)
        print("[LCD] |" + row + "|")
