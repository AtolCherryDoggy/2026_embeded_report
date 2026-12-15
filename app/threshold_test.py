# threshold_test.py — 임계값 실험 (담당 B)
# 사용: python3 app/threshold_test.py
#
# patterns.json 을 읽어서
#   같은 사람끼리 거리의 최대값  (이보다 크면 본인도 못 알아본다)
#   다른 사람과 거리의 최소값    (이보다 작으면 남을 본인으로 착각한다)
# 을 출력한다. 두 값 사이가 쓸 수 있는 임계값 범위다.
import os, json

DB_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "patterns.json")

def distance(a, b):                 # pet.py 와 같은 유클리드 거리
    total = 0
    for i in range(len(a)):
        total += (a[i] - b[i]) ** 2
    return total ** 0.5

def same_person_distances(db):      # 한 사람의 샘플끼리 모든 쌍
    result = []
    for name in db:
        samples = db[name]
        for i in range(len(samples)):
            for j in range(i + 1, len(samples)):
                result.append(distance(samples[i], samples[j]))
    return result

def other_person_distances(db):     # 서로 다른 두 사람의 샘플 모든 쌍
    result = []
    names = list(db)
    for i in range(len(names)):
        for j in range(i + 1, len(names)):      # 같은 두 사람을 두 번 세지 않는다
            for a in db[names[i]]:
                for b in db[names[j]]:
                    result.append(distance(a, b))
    return result

def main():
    with open(DB_PATH) as f:
        db = json.load(f)
    if len(db) < 2:
        print("두 사람 이상 학습해야 비교할 수 있어요. 지금:", list(db))
        return
    same_max = max(same_person_distances(db))
    other_min = min(other_person_distances(db))
    print("사람 수:", len(db), " 이름:", ", ".join(db))
    print("같은 사람끼리 최대 거리: %.3f" % same_max)
    print("다른 사람과 최소 거리:   %.3f" % other_min)
    if same_max < other_min:
        print("완벽히 갈립니다. 추천 THRESHOLD = %.3f (두 값의 중간)" % ((same_max + other_min) / 2))
    else:
        print("안 갈립니다. 리듬을 더 다르게 고르거나, 두드림을 7번으로 늘리는 걸 팀과 상의하세요.")

main()
