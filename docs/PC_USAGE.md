# PC dashboard와 자동 보고서

## 설치와 실행

Python3.12 환경에서:

```sh
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r pc/requirements.txt
python -m pc.dashboard --list-ports
python -m pc.dashboard --port /dev/cu.usbmodemXXXX --baud 500000 --no-auto
```

처음에는 `--no-auto`로 배선을 확인한다. 네 노드의 HELLO가 도착하면 현재 PC run을 연결하기 위해 DMA mode command를 한 번 보낸다. CPU 지표는 기준 보정 전에는 N/A다. 정상 배선 후 `--no-auto`를 빼고 실행하면 시작 시 자동 비교를 수행한다. Windows 포트 예시는 `--port COM5`다.

상단의 연결 상태 칸에는 #1·#2·#3·Uno가 PC에 마지막으로 데이터를 보낸 시점이 표시된다. #1의 유선 데이터가 없더라도 #2가 CRC를 통과한 광 프레임을 받으면 #1 칸에 그 사실을 함께 표시한다. `#3 상태 조회`는 현재 시험 번호를 바꾸지 않고 분석 보드의 응답을 확인한다.

연결 대기 중에도 수신한 파형, FFT, 측정값을 화면에서 확인할 수 있다. 연결 대기 중의 측정값은 자동 비교 보고서에서 제외한다. 네 보드의 HELLO가 확인되면 모드 전환, CPU 기준 보정, 지터 진단, 자동 비교 버튼을 사용할 수 있다. BER는 #1 송신 참조와 #2 복조 결과가 맞아야 계산된다.

## 화면

### 슬라이드 가변저항 속도 모드

#1에 `TX_ON_INPUT=speed sh scripts/flash_stm32.sh 1`로 속도 펌웨어를 올리고 대시보드를 `--no-auto`로 실행한다. 센서 탭의 큰 글씨에 "속도 NN%"가 표시된다. 슬라이더 양 끝에는 불감대가 있어 0%와 100%에 확실히 닿는다. 속도는 1% 단위이며 히스테리시스를 적용한다. ADC 60~3700을 0~100%로 매핑한다. 속도가 바뀌면 광 프레임을 보내고, 마지막 송신 300ms 후 확인용 프레임을 한 번 더 보낸 뒤, 멈춰 있는 동안 1초마다 keep-alive 프레임을 보낸다. 3.5초보다 오래된 데이터를 버리는 수신기/대시보드/웹 시뮬레이터가 현재 속도를 계속 표시하도록 하기 위해서다. 따라서 슬라이더가 멈춰 있어도 레이저는 약 1초에 한 번 짧게 깜빡인다. 보드의 B1을 누르면 정지가 latch되어 "정지"가 표시된다. 정지 중 프레임은 슬라이더 ADC 필드 = 0, 속도 = 0(+ STOP 플래그)을 담아 대시보드와 웹 시뮬레이터 모두 0을 표시한다. 슬라이더를 3% 이상 움직이면 해제된다.

슬라이드 가변저항 배선(5V 구동, 10kΩ/15kΩ 분압)은 `docs/WIRING.md` 5절을 따른다.

#### 뒷차 상태(역방향 광)

#2의 D7에서 #1의 A2로 가는 역방향 광 링크로 뒷차가 ACK를 돌려보낸다. #2는 CRC가 맞는 정방향 프레임마다 받은 payload를 그대로 되돌려 보내고, #1은 보낸 값과 비교한다. #2의 파란 B1 버튼은 "정지 요청"을 토글한다. 센서 탭의 "#2 뒷차 ACK · 역방향 광 (#2 D7 → #1 A2)" 카드에 ACK 프레임 번호와 일치 여부, 정지 요청 또는 뒷차가 받은 속도, 일치 횟수/ACK 수(일치 비율), 경과 시간이 표시된다. 정방향 프레임이 없으면 ACK도 없다. **주의:** #2의 D12(PA6)는 레이저 출력이 아니라 64 kHz 약 3 % 듀티의 진단 펄스(PA6→PB7 지터 점퍼용)를 낸다. 레이저를 #2 D12에 달면 항상 희미하게 켜져 있고 데이터가 없어 #1이 아무것도 받지 못한다. 반드시 D7에 연결하고, 레이저는 GPIO에 직결하므로 STM32 핀 전류 한계(약 20 mA)로 빔이 약하다. 수광부에 똑바로 겨누고 거리를 짧게 둔다([WIRING.md](WIRING.md) 6.3). 업로드는 #1 `TX_ON_INPUT=speed sh scripts/flash_stm32.sh 1`, #2 `sh scripts/flash_stm32.sh 2`, #3 `sh scripts/flash_stm32.sh 3`이다. 이 기능은 #1 속도 빌드에서만 동작한다.

#### 웹 시뮬레이터(Little Highway)

데스크톱 Chrome/Edge에서 https://lifi-little-highway-ire.ireman0811.chatgpt.site/ 를 연다. 입력 모드를 "PRJ2 · 우노 USB"로 선택하고 "우노 USB 연결"을 눌러 Uno 포트를 고른다(500,000 baud). 앞차 속도는 #1의 유선 TX_REFERENCE에서, 뒷차 속도는 #2가 CRC를 통과한 광 프레임에서 가져오며 0~5V를 0~120 km/h로 표시한다. Uno 포트는 한 프로그램만 열 수 있으므로 PC 대시보드를 먼저 닫는다. 웹 페이지에서 DMA ON/OFF 같은 명령을 보내는 규칙은 [WEB_CONTROL.md](WEB_CONTROL.md)를 따른다.

#### 변조 방식

레이저는 ON/OFF 두 레벨만 쓰는 NRZ OOK다. TIM3 PWM은 타이머로만 쓰며 bit마다 duty는 100%(bit 1 = ON) 또는 0%(bit 0 = OFF)이고 bit당 1 chip이다. Low/Mid/High = 1/2/4 kbit/s(bit 시간 1/0.5/0.25 ms)이며, 프레임 1개 = 35 byte = 280 bit chip + 어두운 8 chip = 288 chip(약 288/144/72 ms)이다. payload 본문 29 byte는 PN9으로 whitening해서 전송한다(수신기가 CRC 전에 복원하므로 PC/웹에 보이는 payload는 같다).

다시 올려야 하는 보드는 #1뿐이다. #2/#3/Uno는 그대로 두고 대시보드만 다시 시작한다. 조이스틱 모드(`TX_ON_INPUT=1`, `draw`)도 남아 있지만 조이스틱을 배선해야 사용할 수 있다.

### 광 조이스틱 그림판

스틱을 가운데 놓고 #1에 `TX_ON_INPUT=draw sh scripts/flash_stm32.sh 1`로 그림판용 임시 펌웨어를 올린다. 대시보드를 `--no-auto`로 실행하고 세 번째 탭을 연다. 스틱을 움직이면 X/Y에 따라 선을 그린다. 스틱을 가운데로 놓으면 펜을 떼고, 스틱을 클릭하면 그림이 지워진다. 가운데 위치는 부팅 때 읽은 X/Y를 기준으로 한다.

#1의 그림판 펌웨어는 X/Y를 광 프레임으로만 보내며 UART 송신 참조와 송신 완료 프레임을 생략한다. #2에서 광 복조하고 CRC를 통과한 그림판 프레임이 #3과 Uno를 거쳐 PC로 전달된다. 좌표가 누락되면 다음 점에서 새 획을 시작한다. 그림판을 사용할 때는 자동 DMA/IRQ 비교를 실행하지 않는다. 일반 연속 송신으로 돌아가려면 `sh scripts/flash_stm32.sh 1`을 실행한다.

`송수신 데이터` 탭은 #1/#2 수신기의 RX_STATUS(에러 코드, OK/CRC/헤더/ACK 카운터, contrast·level·peak)와 #1 송신, #1 수신(ACK), #2 수신, #2 송신(ACK) 프레임 목록(최근 60개, 최신이 위), 코드 변경 이벤트를 보여준다. 코드가 0이 아니면 빨간색으로 표시된다. 코드 표는 [WEB_CONTROL.md](WEB_CONTROL.md)를 참고한다.

`센서 및 광원` 탭에서 #3 조도 ADC, #1 조이스틱 X/Y와 스위치, #2 KY-026의 최근 ADC와 파형 범위·변화폭을 확인한다. 각 값에 마지막 수신 시점이 표시된다. 조이스틱은 CRC를 통과한 일반 센서 프레임을 사용하며 PRBS 시험 중에는 대기 상태를 표시한다. IR 송신기와 레이저는 D12(PA6)를 공유한다. 연결한 종류를 화면에서 직접 선택하고, #1 송신 참조와 #2 광 수신 CRC로 동작을 확인한다. 광출력 세기는 측정하지 않는다.

-256점 시간 파형: 연속 ADC snapshot, Fs64kHz.
-256점 FFT:0~32kHz,250Hz 간격, firmware의 Hann/DFT/N 스케일.
-분석 노드 BER 추이, 비교 bit 수, 오류 수, 누락, 정렬 coverage, 오류0일 때95%상한3/N.
-복원 payload의 seq/CRC/hex. PRBS 시험과 일반 센서 payload를 구분한다.
-노드별 CPU idle 추정 게이지, ADC acquisition/consumer 누락률, 별도 trigger 지터 진단.
-모드·속도·적응 제어, 자동 시험, 중단/저장, CPU 보정, 지터 진단.

모드 요청은 #3의 APPLIED ACK가 있어야 완료다. #1/#2 ACK나 다른 run/epoch의 ACK를 완료로 처리하지 않는다. 제어는 하나씩 전송하며 최대3회 같은 command ID로 재시도한다. 자동 시험 중 수동 변경은 기존 시험을 canceled/partial로 저장한다. 이미 전송한 명령은 ACK까지 추적하고 자동 후속 동작만 취소한다. 중단/수동 요청은 그 다음에 보내므로 보정·전환 중에도 busy 충돌을 피한다. #3 B1 짧게는 firmware mode 전환, 길게는 연결된 PC 자동시험 시작/취소 요청이다.

## 자동 비교 순서

1.네 HELLO와72/16MHz clock 확인. 누락이면 시험을 시작하지 않는다.
2.세 보드 idle baseline 보정, AMC OFF, PRBS ON.
3.Low/Mid/High 각 속도에서 ABBA 또는 BAAB 순서. seed와 순서를 manifest에 기록한다.
4.각 구간 settle0.5s, 측정5s. settle에 걸친 첫1초 CPU report는 comparison에서 제외한다.
5.STOP→1.2s tail wait→최종 BER/missing 수집→별도20ms trigger 진단.
6.12개 구간 이후 baseline 재보정. 처음/끝 차이가2%를 넘거나 유효 node CPU window가 빠지면 실패/부분 보고서로 표시한다.
7.PRBS OFF, DMA ON, AMC ON으로 돌아가고 보고서를 저장한다.

초기 설계의75~90초보다 tail wait/재보정/ACK 경계가 추가되어 **약100~125초**를 예상한다. 센서·명령 응답 상태에 따라 달라진다.5분 발표에서는 약2분 자동 비교 후 모드/빛 차단/주변광 변화를 시연하는 구성이 가능하다.

## 보고서

`reports/<run_id>-<한국시간>/` 아래:

- `manifest.json`: source가 SERIAL HARDWARE인지 SIMULATED인지, 성공/실패/부분 상태, seed, 계획, baseline drift, parser/누락 정보.
- `windows.csv`: 모든 phase와 validity를 포함한 수치.
- `diagnostics.csv`: trigger capture 진단.
- `optical_summary.csv`: 분석 노드 BER/누락 결과.
- `comparison.png`: CPU, BER, wireless loss, acquisition loss, consumer loss, trigger 지터.
- `report.html`: 표와 그래프.

CPU 그래프는 measurement phase만 쓴다. raw CSV에는 startup/transition/tail도 남겨 검토할 수 있다. ADC/BER counter는 epoch 누적값이며, CPU는1초 window 값이다. N/A/invalid를0으로 대체하지 않는다. BER는 정렬된 payload에 대한 조건부 값이므로 missing/coverage를 함께 봐야 한다.

## 하드웨어 없는 검사

```sh
python -m pc.dashboard --simulate --duration 5
python -m pc.dashboard --simulate --headless --fast-auto
```

`--simulate`는 합성 데이터가 실제 encoder/parser/ACK/보고서 경로를 통과하는 검사다. 실제 성능이 아니며 화면과 파일에 표시된다. `--fast-auto`는 합성 시험에만 허용하고 비교 시간을 줄여 전체 상태기계를 검사한다.실물 시리얼에는 사용할 수 없다.

실제 연결도 화면 없이 기록 가능하다:

```sh
python -m pc.dashboard --headless --port /dev/cu.usbmodemXXXX
```

`--duration 30`을 붙이면30초에 종료하며 미완료 시험은 partial/canceled로 저장한다. 실제 자동 시험을 끝내려면 duration을 충분히 두거나 생략한다.

## 운영 제한

- 전기/광학 특성은 소프트웨어 시뮬레이션으로 검증되지 않는다.
- 통신이 끊어지거나 잘못된 ACK/조각이 오면 결과를 성공으로 만들지 않는다.
- 화면을 닫는 것만으로 광원 전원이 물리적으로 꺼지는 것은 아니다. 종료 전 중단 버튼으로 제어 요청하고 필요하면 광원 전원을 분리한다.
- 데이터가 오래 쌓이면 window history는최대20,000개로 제한하고 잘린 수를 manifest에 남긴다.

비교 막대의 BER·wireless loss는 trial/epoch의 마지막 tail 카운터를 사용해 오류수/비교bit수 또는 누락수/송신수를 합산한다. acquisition/consumer loss도 마지막 완료 half 카운터를 합산한다.1Hz 누적 비율의 산술평균을 시험 BER로 쓰지 않는다. 점은 원래1Hz snapshot을 유지한다. BER/손실 분모는 해당 epoch 전체(안정화·측정·마지막 frame drain)이며 CPU 막대만 measurement window 평균이다. 반복 실행은 이전 시험의 baseline 행을 새 시험에 섞지 않는다.
