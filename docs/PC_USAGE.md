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

### 슬라이드 가변저항 = 앞차 브레이크 페달

#1에 `sh scripts/flash_stm32.sh 1`로 펌웨어를 올리고 대시보드를 `--no-auto`로 실행한다. #1 앞차는 전원을 켜면 기본 80 km/h(100 %)로 주행하고, 센서 탭의 큰 글씨에 "속도 NN.N km/h"가 표시된다(km/h = % × 0.8). 슬라이더는 속도가 아니라 **앞차 브레이크 페달**(0~100 %)이다. 누르는 동안 앞차가 페달 × `FRONT_DECEL`(펌웨어 상수 main.c, 기본 50 %/s = 전부 누르면 40 km/h/s, 80→0 km/h 2초, 페달 50 %면 4초, 25 %면 8초)로 감속하고, 2 % 미만이면 페달을 푼 것으로 보고 `FRONT_ACCEL`(기본 12 %/s ≈ 9.6 km/h/s, 0→80 km/h 약 8.3초)로 다시 80 km/h까지 가속한다. 슬라이더 양 끝에는 불감대가 있어 0%와 100%에 확실히 닿는다. ADC 60~3700을 0~100%로 매핑한다. 광 프레임은 기본적으로 쉬지 않고 연속 송신한다(`TX_INTERVAL_MS` 기본 0, High 4 kbit/s에서 프레임 72 ms, 뒷차는 초당 약 14회 갱신). 연속 4 kbit/s NRZ에서는 레이저가 초당 수천 번 켜졌다 꺼져 눈에는 계속 켜진 것으로 보인다. 예전처럼 1초에 한 번 깜빡이던 동작(Low에서 0.29초 burst)은 `TX_INTERVAL_MS=1000 sh scripts/flash_stm32.sh 1`로 되돌릴 수 있고, 이 경우 속도·페달·STOP이 바뀔 때 송신하고 300ms 후 확인 프레임 한 번, 이후 1초마다 keep-alive를 보낸다(3.5초보다 오래된 데이터를 버리는 수신기/대시보드/웹 시뮬레이터가 속도를 계속 표시하게 하기 위함). 세 보드 모두 전원을 켜면 기본 속도는 High(4 kbit/s)이고 대시보드의 기본 상태도 High이다. 속도는 PC/웹(SET_RATE)에서 바꿀 수 있고, 부팅 기본값은 `DEFAULT_RATE=0 sh scripts/flash_stm32.sh 1`(2, 3도 동일; 0 Low, 1 Mid, 2 High, 세 보드가 같아야 함)로 바꾼다. #1 보드의 B1은 비상정지다(브레이크 100 % latch, "정지" 표시). 슬라이더(페달)를 3% 이상 움직이면 해제된다. 속도 프레임 payload(16 B, little-endian): [0..1] 슬라이더 ADC(앞차 브레이크 페달 원시값), [2..3] 속도 %(0..100 정수), [4..5] 브레이크 x10(0..1000, STOP이면 1000), [6..7] 속도 x10(0..1000), [8..9] flags(bit13 속도 프레임, bit14 앞차 STOP + 코드 5가 bit8..10, bit15 브레이크/속도 x10 필드 있음), [10..11] seq, [12..15] ms.

슬라이드 가변저항 배선(5V 구동, 10kΩ/15kΩ 분압)은 `docs/WIRING.md` 5절을 따른다.

#### 뒷차 브레이크 (스텝모터)

광 링크는 #1 → #2 단방향이다(역방향 ACK 링크는 제거됨). #2에는 스텝모터 브레이크(SBD-KH56KM2-901, 드라이버 내장 모듈, STP/DIR/EN = D7/D6/D5, [WIRING.md](WIRING.md) 6.4)가 있다. 뒷차 브레이크는 조작하지 않고 자동이다. 모터 각도 = 앞차 브레이크 페달 % × 90°다(앞차 정지 = 90°). 값이 커지면 즉시 움직이고, 실제 뒤따르는 차처럼 앞차가 다시 속도를 낼 때까지 각도를 유지한다(페달을 줄여도 안 내려가고, 수신한 앞차 속도가 오르기 시작하면 현재 페달 값, 보통 0°로 돌아간다. 앞차 STOP은 해제되고 속도가 오를 때까지 90°). 광 링크가 1.5초 끊기면 뒷차는 앞차를 모르고 브레이크를 0°로 풀어 충돌한다. 예: 페달 60 %를 1초부터 → 54°, 4초에 30 %로 줄여도 54°, 4.5초에 놓으면 앞차 속도가 오르며 약 4.9초에 0°. 브레이크 값이 없는 옛 #1 펌웨어(flags bit15 없음)도 같은 규칙이며 각도는 속도 하락률(`BRAKE_FULL_DECEL`)로 정하고 앞차 속도가 오르면 해제한다. 뒷차 모델: 뒷차(#2)는 뒤따르는 차를 시뮬레이션한다(자기 속도와 앞차와의 간격). 앞차 제동 x(m/s²) = 앞차 페달 % × `FRONT_DECEL`(50 %/s of 80 km/h, 전체 페달 11.1 m/s²)이며 광 속도 프레임의 페달 필드로 안다. **뒷차 제동 = x · (1 − e^(−k/d))**(d = 간격 m, k = `REAR_K_M` 100 m): 가까우면 x에 가깝고 멀면 약하며 x를 넘지 않는다(연쇄 급정거 없음). 완만한 간격 제어기(제동 2 m/s² 이하, 앞차 가속의 1.5배 이하)가 간격을 `REAR_GAP_M` 32 m로 유지하며, 따라잡는 동안 뒷차는 순항 속도의 10 %까지(88 km/h) 올라갈 수 있어 REAR_STATE rear_speed_x10은 최대 1100이다. **광 프레임이 1.5초 없으면(빔 차단) 뒷차는 앞차를 전혀 모른다**: 속도를 유지하고 제동하지 않으며 스텝모터는 0°로 가므로 앞차와 충돌한다(웹은 유선 TX_REFERENCE의 실제 앞차 속도로 충돌을 계산한다). 스텝모터 각도 = 뒷차 제동 / 11.1 m/s² × 90°이며 즉시 조여지고 앞차 속도가 오르면 풀린다(기존 규칙), 링크가 fresh가 아니면 0°로 풀린다. 시뮬레이션(앞차 전제동 3초 후 해제): 최소 간격 약 21.8 m, 충돌 없음, 32 m로 복귀. 빔을 1.8초부터 막으면 약 4.4초에 충돌. `REAR_K_M`(100), `REAR_GAP_M`(32)은 main.c의 컴파일 상수이며 Makefile/환경 변수로 전달되지 않는다. 센서 탭의 "#2 뒷차 브레이크 (스텝모터, 자동)" 카드에 앞차 속도, 브레이크 각도/목표, 뒷차 속도(%와 km/h, 최대 88 km/h), 간격(m), 광 링크 상태(1.5초), 각도, 움직임·해제 중 상태, 출처(앞차 브레이크/앞차 정지/전원 자가 점검)가 표시된다(REAR_STATE 0x14). 브레이크는 전원을 켤 때 기계적으로 풀린 위치여야 한다(홈 센서 없음). **주의:** #2의 D12(PA6)는 64 kHz 진단 펄스 출력이므로 아무 부하도 연결하지 않는다. 빌드 옵션은 [WIRING.md](WIRING.md) 6.4의 `BRAKE_*` 환경 변수다(예: `BRAKE_PULSES_90=400 sh scripts/flash_stm32.sh 2`). 업로드는 #1 `sh scripts/flash_stm32.sh 1`, #2 `sh scripts/flash_stm32.sh 2`, #3 `sh scripts/flash_stm32.sh 3`이다.

#### 웹 시뮬레이터(Little Highway)

데스크톱 Chrome/Edge에서 https://lifi-little-highway-ire.ireman0811.chatgpt.site/ 를 연다. 입력 모드를 "PRJ2 · 우노 USB"로 선택하고 "우노 USB 연결"을 눌러 Uno 포트를 고른다(500,000 baud). 앞차 속도는 #1의 유선 TX_REFERENCE에서, 뒷차 속도는 #2의 REAR_STATE(브레이크 반영)에서 가져오며 0~5V를 0~80 km/h로 표시한다. Uno 포트는 한 프로그램만 열 수 있으므로 PC 대시보드를 먼저 닫는다. 웹 페이지에서 DMA ON/OFF 같은 명령을 보내는 규칙은 [WEB_CONTROL.md](WEB_CONTROL.md)를 따른다.

#### 변조 방식

레이저는 ON/OFF 두 레벨만 쓰는 NRZ OOK다. TIM3 PWM은 타이머로만 쓰며 bit마다 duty는 100%(bit 1 = ON) 또는 0%(bit 0 = OFF)이고 bit당 1 chip이다. Low/Mid/High = 1/2/4 kbit/s(bit 시간 1/0.5/0.25 ms)이며, 프레임 1개 = 35 byte = 280 bit chip + 어두운 8 chip = 288 chip(약 288/144/72 ms)이다. 기본 속도는 High(72 ms)다. payload 본문 29 byte는 PN9으로 whitening해서 전송한다(수신기가 CRC 전에 복원하므로 PC/웹에 보이는 payload는 같다).

다시 올려야 하는 보드는 #1뿐이다. #2/#3/Uno는 그대로 두고 대시보드만 다시 시작한다.

`송수신 데이터` 탭은 #2 수신기의 RX_STATUS(에러 코드, OK/CRC/헤더 카운터, contrast·level·peak)와 #1 송신, #2 수신 프레임 목록(최근 60개, 최신이 위), 코드 변경 이벤트를 보여준다. 코드가 0이 아니면 빨간색으로 표시된다. 코드 표는 [WEB_CONTROL.md](WEB_CONTROL.md)를 참고한다.

`센서 및 광원` 탭에서 #3 조도 ADC, #1 앞차(속도 km/h, 브레이크 페달 %, STOP, 슬라이더 ADC), #2 KY-026의 최근 ADC와 파형 범위·변화폭을 확인한다. 각 값에 마지막 수신 시점이 표시된다. 이 값은 CRC를 통과한 속도 프레임을 사용하며 PRBS 시험 중에는 대기 상태를 표시한다. IR 송신기와 레이저는 D12(PA6)를 공유한다. 연결한 종류를 화면에서 직접 선택하고, #1 송신 참조와 #2 광 수신 CRC로 동작을 확인한다. 광출력 세기는 측정하지 않는다.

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
(참고) 비교 중 #2의 스텝모터 브레이크는 0° ↔ 90°를 계속 왕복하며 STP 펄스를 TIM1이 만든다(DMA ON은 하드웨어 burst, OFF는 update 인터럽트). 따라서 #2의 CPU 수치에 스텝모터 부하가 DMA/IRQ 차이로 포함된다.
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
