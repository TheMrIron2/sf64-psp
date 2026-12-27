# Analog stick calibration

The PSP controller API reports unsigned bytes from 0 to 255 with nominal
centre 128. X increases to the right and Y increases down. PPSSPP's input
research describes PSP input using a square range, where both axes can approach
their limits together. The byte range alone cannot establish what an individual
nub, Vita stick or emulator input configuration will report at its rim.
[PSPSDK controller API](https://pspdev.github.io/pspsdk/structSceCtrlData.html) ·
[PSP controller axis encoding](https://emudocs.layle.dev/PSP/Controller/) ·
[PPSSPP input research](https://blog.yifangu.com/2021/07/06/fixing-analog-stick-input-in-ppsspp/)

An original N64 controller sends signed counts with positive Y up. The
octagonal gate produces different counts at cardinal and diagonal stops.
Reported measurements for fresh sticks are around 83–85 at the cardinals and
67–70 per axis on a diagonal. Nintendo's programming cautions give lower
guaranteed minima and account for wear. The port targets a symmetric
84-count cardinal and 68-count diagonal as a nominal fresh controller.
[Nintendo programming cautions](https://ultra64.ca/files/documentation/online-manuals/man/caution/caution/index3.html) ·
[Original stick measurements](https://nfggames.com/forum2/index.php?topic=5803.80)

The [PSP mapping](../src/psp/input_stick.h) normalises each side of the centre
using its own span and flips Y. It scales both axes together to map the square
to the octagon. This preserves the direction of the normalised input and
keeps travel proportional along each direction before rounding to N64 counts.
The map uses the firmware's reported coordinates with a fixed centre.

[Star Fox 64's input processing](../src/sys/sys_joybus.c) subtracts 16 per
axis outside its deadzone and caps each output at 60. Flight uses these
processed axes for pitch and yaw. A somersault checks for Y below −50, so
diagonal calibration also affects when that threshold is reached.
[Flight and manoeuvre code](../src/engine/fox_play.c)

| Stick position | PSP bytes X, Y | Mapped N64 X, Y | Gameplay X, Y |
| --- | --- | --- | --- |
| Centre | 128, 128 | 0, 0 | 0, 0 |
| Full right | 255, 128 | 84, 0 | 60, 0 |
| Full up | 128, 0 | 0, 84 | 0, 60 |
| Full up-right | 255, 0 | 68, 68 | 52, 52 |
| Halfway to up-left | 64, 64 | −34, 34 | −18, 18 |

The previous mapping produced (60, 60) in gameplay at the top-right corner
of the PSP byte range.

## Verify on a host

From the repository root, compile and run the test against the production
mapping and deadzone code. It covers all 65,536 possible PSP byte pairs and
checks the original deadzone across all 256 signed inputs.

```sh
cc -std=c99 -O2 -Wall -Wextra -Werror -D_LANGUAGE_C -I. -Iinclude scripts/psp/test_stick.c -o /tmp/sf64-test-stick
/tmp/sf64-test-stick
```

## Verify on hardware

1. With a PSP controller tester that reports raw bytes, record centre after
   releasing from all eight directions. Hold the nub against the rim at the
   four cardinals and four diagonals, then slowly sweep the rim both ways.
   Record the paired readings at each stop with the PSP model and firmware
   version. The table assumes ideal byte endpoints. Sony documents a system
   calibration under **Settings → System Settings → System Information**
   where you rotate the nub around its full travel. Record readings before
   and after if you use it.
   [Sony PSP manual](https://www.playstation.com/content/dam/global_pdc/en/corporate/support/manuals/psp-docs/ENEU_PSP%20E-1000_Web.pdf#page=9)
2. Use [mimi](https://github.com/wermipls/mimi) with an original N64 controller
   to record the raw centre, eight gate stops and rim sweep. Run the captured
   PSP pairs through the port's mapping and compare the results with the N64
   counts. Apply the 16-count subtraction and 60-count cap to both sets of
   N64 counts for the gameplay comparison. Keep the original
   controller's condition with the results.
3. Compare the original game and PSP port in the title menu, Corneria and
   an All-Range stage. On the PSP use 16:9 at 480 × 272 and repeat a basic
   steering check in 4:3. Check small aim corrections, diagonal steering,
   full pitch and the pull into a boosted somersault. Close the PSP menu
   while holding the nub off-centre and verify that aim resumes after it
   returns to the game's deadzone.
