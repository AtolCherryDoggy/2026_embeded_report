#!/bin/bash
# led_test.sh — LED 배선 테스트 (드라이버 없이 GPIO 핀을 직접 켜고 끈다)
#
# 사용:  sudo bash tools/led_test.sh        → 하양 LED (GPIO 16)
#        sudo bash tools/led_test.sh 20     → 초록 LED (GPIO 20)
#        sudo bash tools/led_test.sh 12     → 빨강 LED (GPIO 12, 원래 21에서 옮김)
#
# 이 스크립트로 켜지면 배선은 정상이다. 안 켜지면 배선(방향, 저항, GND)을 본다.
# 그 핀을 쓰는 드라이버(button.ko, statusled.ko)를 올리기 전에 실행한다.

PIN=${1:-16}

case $PIN in
    16) NAME="하양"; DRIVER="button" ;;
    20) NAME="초록"; DRIVER="statusled" ;;
    12) NAME="빨강"; DRIVER="statusled" ;;
    *)  echo "16(하양), 20(초록), 12(빨강) 중 하나를 주세요."; exit 1 ;;
esac

if ! command -v pinctrl > /dev/null; then
    echo "pinctrl 명령이 없어요. Raspberry Pi OS의 raspi-utils 패키지에 들어 있어요."
    exit 1
fi

# 드라이버가 같은 핀을 쓰고 있으면 서로 충돌하므로 멈춘다
if lsmod | grep -q "^$DRIVER "; then
    echo "$DRIVER.ko 가 올라가 있어요. 먼저 내린 뒤 다시 실행하세요:"
    echo "  sudo rmmod $DRIVER"
    exit 1
fi

echo "GPIO $PIN ($NAME LED) 테스트를 시작합니다."

for i in 1 2 3; do
    pinctrl set "$PIN" op dh        # 출력 + HIGH(3.3V) → 켜짐
    echo "  [$i/3] 켜짐"
    sleep 1
    pinctrl set "$PIN" op dl        # 출력 + LOW(0V) → 꺼짐
    echo "  [$i/3] 꺼짐"
    sleep 0.5
done

pinctrl set "$PIN" op dh
echo "  5초 동안 켜 둡니다. 밝기를 확인하세요."
sleep 5
pinctrl set "$PIN" op dl

pinctrl set "$PIN" ip               # 처음처럼 입력으로 되돌린다
echo "끝. 깜빡였다면 배선은 정상이에요."
