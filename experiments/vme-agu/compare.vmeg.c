#include <me-core-mapper/me-core.h>
#include <me-core-mapper/vme-fu-opcodes.h>

.kernel dryMix direct {
  Agu pcm = { count: 175, offset: 256 };
  Agu(2) gain = { count: 175, offset: 32, inner0: { count: 21, step: 1 }, repeat: true };
  Agu rd = { count: 175, offset: 256, cyc: 11 };
  Agu prod = { count: 175, offset: 256, cyc: 9 };
  Agu sum = { count: 175, offset: 256, cyc: 20 };
  .pe0 { .top = pcm; .base = rd; .write = prod; .spad = clamp(top0 * top1 >> 16, -32768, 32767); }
  .pe1 { .top = gain; .base = rd; .write = prod; .spad = clamp(top0 * top2 >> 16, -32768, 32767); }
  .pe2 { .top = gain; .base = rd; .write = sum; .spad = clamp(base2 + base0, -32768, 32767); }
  .pe3 { .base = rd; .write = sum; .spad = clamp(base3 + base1, -32768, 32767); }
}

.kernel wetGain direct {
  Agu(2) gain = { count: 175, offset: 32, inner0: { count: 21, step: 1 }, repeat: true };
  Agu rd = { count: 175, offset: 256 }, prod = { count: 175, offset: 512, cyc: 6 };
  .pe0 { .base = rd; .write = prod; .spad = top3 * base0 >> 16; }
  .pe1 { .base = rd; .write = prod; .spad = top3 * base1 >> 16; }
  .pe3 { .top = gain; }
}

.kernel wetSum direct {
  Agu rd = { count: 175, offset: 512 }, wet = { count: 175, offset: 768 };
  Agu outA = { count: 175, offset: 256, cyc: 9 }, outB = { count: 175, offset: 768, cyc: 9 };
  .pe0 { .base = rd; .write = outA; .spad = clamp(top0 + base0, -32768, 32767); }
  .pe1 { .base = rd; .write = outA; .spad = clamp(top0 + base1, -32768, 32767); }
  .pe2 { .base = wet; .write = outB; .spad = clamp(base2 + base0, -32768, 32767); }
  .pe3 { .base = wet; .write = outB; .spad = clamp(base3 + base1, -32768, 32767); }
}

void audit(volatile unsigned* local) {
  @kernel dryMix clear | config | exec, wetGain clear | config | exec, wetSum clear | config | exec {
    .async { local[0] += 1; }
    .async { local[1] += 1; }
    .async { local[2] += 1; }
  }
}
