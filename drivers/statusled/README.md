# statusled — 초록·빨강 상태 LED 드라이버 (담당 B)

`/dev/statusled`에 1바이트를 쓰면 LED가 켜지고 꺼집니다.

| 값 | 초록 (GPIO 20) | 빨강 (GPIO 21) |
| --- | --- | --- |
| `0x00` | 끔 | 끔 |
| `0x01` | 켬 | 끔 |
| `0x02` | 끔 | 켬 |
| `0x03` | 켬 | 켬 |

## 빌드 (우분투 VM)

```bash
cd drivers/statusled
make KDIR=~/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
```

`KDIR`은 라즈베리파이에 설치된 커널을 빌드한 소스 트리로 바꿔 주세요.

## 단독 테스트 (라즈베리파이)

```bash
sudo insmod statusled.ko
dmesg | tail -n 3              # "statusled: loaded" 가 보이면 OK
ls -l /dev/statusled           # 장치 파일이 생겼는지
pinctrl get 20,21              # 둘 다 op(출력)로 나오는지

printf '\x01' | sudo tee /dev/statusled > /dev/null   # 초록만
printf '\x02' | sudo tee /dev/statusled > /dev/null   # 빨강만
printf '\x03' | sudo tee /dev/statusled > /dev/null   # 둘 다
printf '\x00' | sudo tee /dev/statusled > /dev/null   # 끔

sudo rmmod statusled
```

⚠️ **`echo` 말고 `printf`를 쓰세요.** `echo`는 끝에 줄바꿈(`0x0A`)을 붙이는데, 드라이버가 그것까지 한 바이트로 처리해서 마지막에 **빨강만 켜진 상태**가 됩니다.

## 같이 확인할 것

- **LCD 드라이버와 같이 올렸을 때 LCD가 계속 동작하는가.** GPFSEL2를 LCD와 나눠 쓰기 때문에, 내 비트만 바꾸는 코드가 맞는지 여기서 드러납니다.
- `rmmod` 뒤에 LED가 꺼지는가.
