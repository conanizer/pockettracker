/*
 * Copyright 2012 Google Inc.
 * 
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 * 
 *      http://www.apache.org/licenses/LICENSE-2.0
 * 
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifdef VERBOSE
#include <iostream>
#endif

#include "synth.h"
#include "fm_op_kernel.h"
#include "fm_core.h"

// Changed for PocketTracker: in a namespace of its own.
namespace msfa {

using namespace std;

struct FmOperatorInfo {
  int in;
  int out;
};

enum FmOperatorFlags {
  OUT_BUS_ONE = 1 << 0,
  OUT_BUS_TWO = 1 << 1,
  OUT_BUS_ADD = 1 << 2,
  IN_BUS_ONE = 1 << 4,
  IN_BUS_TWO = 1 << 5,
  FB_IN = 1 << 6,
  FB_OUT = 1 << 7
};

struct FmAlgorithm {
  int ops[6];
};

// Changed for PocketTracker: 50 algorithms, the DX7's then songcore's (fm_patch.h). A four- or
// two-operator one leaves the first slots silent.
const FmAlgorithm algorithms[50] = {
  { { 0xc1, 0x11, 0x11, 0x14, 0x01, 0x14 } }, // 1
  { { 0x01, 0x11, 0x11, 0x14, 0xc1, 0x14 } }, // 2
  { { 0xc1, 0x11, 0x14, 0x01, 0x11, 0x14 } }, // 3
  { { 0x41, 0x11, 0x94, 0x01, 0x11, 0x14 } }, // 4
  { { 0xc1, 0x14, 0x01, 0x14, 0x01, 0x14 } }, // 5
  { { 0x41, 0x94, 0x01, 0x14, 0x01, 0x14 } }, // 6
  { { 0xc1, 0x11, 0x05, 0x14, 0x01, 0x14 } }, // 7
  { { 0x01, 0x11, 0xc5, 0x14, 0x01, 0x14 } }, // 8
  { { 0x01, 0x11, 0x05, 0x14, 0xc1, 0x14 } }, // 9
  { { 0x01, 0x05, 0x14, 0xc1, 0x11, 0x14 } }, // 10
  { { 0xc1, 0x05, 0x14, 0x01, 0x11, 0x14 } }, // 11
  { { 0x01, 0x05, 0x05, 0x14, 0xc1, 0x14 } }, // 12
  { { 0xc1, 0x05, 0x05, 0x14, 0x01, 0x14 } }, // 13
  { { 0xc1, 0x05, 0x11, 0x14, 0x01, 0x14 } }, // 14
  { { 0x01, 0x05, 0x11, 0x14, 0xc1, 0x14 } }, // 15
  { { 0xc1, 0x11, 0x02, 0x25, 0x05, 0x14 } }, // 16
  { { 0x01, 0x11, 0x02, 0x25, 0xc5, 0x14 } }, // 17
  { { 0x01, 0x11, 0x11, 0xc5, 0x05, 0x14 } }, // 18
  { { 0xc1, 0x14, 0x14, 0x01, 0x11, 0x14 } }, // 19
  { { 0x01, 0x05, 0x14, 0xc1, 0x14, 0x14 } }, // 20
  { { 0x01, 0x14, 0x14, 0xc1, 0x14, 0x14 } }, // 21
  { { 0xc1, 0x14, 0x14, 0x14, 0x01, 0x14 } }, // 22
  { { 0xc1, 0x14, 0x14, 0x01, 0x14, 0x04 } }, // 23
  { { 0xc1, 0x14, 0x14, 0x14, 0x04, 0x04 } }, // 24
  { { 0xc1, 0x14, 0x14, 0x04, 0x04, 0x04 } }, // 25
  { { 0xc1, 0x05, 0x14, 0x01, 0x14, 0x04 } }, // 26
  { { 0x01, 0x05, 0x14, 0xc1, 0x14, 0x04 } }, // 27
  { { 0x04, 0xc1, 0x11, 0x14, 0x01, 0x14 } }, // 28
  { { 0xc1, 0x14, 0x01, 0x14, 0x04, 0x04 } }, // 29
  { { 0x04, 0xc1, 0x11, 0x14, 0x04, 0x04 } }, // 30
  { { 0xc1, 0x14, 0x04, 0x04, 0x04, 0x04 } }, // 31
  { { 0xc4, 0x04, 0x04, 0x04, 0x04, 0x04 } }, // 32
  // 4-op 1..8 in M1 C1 M2 C2 order (the DX21's OP4 OP3 OP2 OP1); M1 has the feedback
  { { 0x04, 0x04, 0xc1, 0x12, 0x21, 0x14 } }, // M1-C1-M2-C2
  { { 0x04, 0x04, 0xc1, 0x05, 0x12, 0x24 } }, // (M1+C1)-M2-C2
  { { 0x04, 0x04, 0xc1, 0x02, 0x25, 0x14 } }, // (M1+(C1-M2))-C2
  { { 0x04, 0x04, 0xc1, 0x12, 0x06, 0x24 } }, // ((M1-C1)+M2)-C2
  { { 0x04, 0x04, 0xc1, 0x14, 0x01, 0x14 } }, // (M1-C1)+(M2-C2)
  { { 0x04, 0x04, 0xc1, 0x14, 0x14, 0x14 } }, // M1-(C1+M2+C2)
  { { 0x04, 0x04, 0xc1, 0x14, 0x04, 0x04 } }, // (M1-C1)+M2+C2
  { { 0x04, 0x04, 0xc4, 0x04, 0x04, 0x04 } }, // M1+C1+M2+C2
  // 2-op: the modulator has the feedback
  { { 0x04, 0x04, 0x04, 0x04, 0xc1, 0x14 } }, // M-C
  { { 0x04, 0x04, 0x04, 0x04, 0xc4, 0x04 } }, // M+C
  // OPL3 4-op, operators 1..4; 1 has the feedback
  { { 0x04, 0x04, 0xc1, 0x12, 0x21, 0x14 } }, // FM-FM: 1-2-3-4
  { { 0x04, 0x04, 0xc4, 0x02, 0x21, 0x14 } }, // AM-FM: 1+(2-3-4)
  { { 0x04, 0x04, 0xc1, 0x14, 0x01, 0x14 } }, // FM-AM: (1-2)+(3-4)
  { { 0x04, 0x04, 0xc4, 0x01, 0x14, 0x04 } }, // AM-AM: 1+(2-3)+4
  // Two OPL voices: the second in slots 2-3, the first in 4-5; each modulator has its own feedback
  { { 0x04, 0x04, 0xc1, 0x14, 0xc1, 0x14 } }, // FM / FM
  { { 0x04, 0x04, 0xc1, 0x14, 0xc4, 0x04 } }, // AM / FM
  { { 0x04, 0x04, 0xc4, 0x04, 0xc1, 0x14 } }, // FM / AM
  { { 0x04, 0x04, 0xc4, 0x04, 0xc4, 0x04 } }, // AM / AM
};

bool FmCore::carrier(int algorithm, int op) {
  if (algorithm < 0 || algorithm >= 50 || op < 0 || op >= 6) return false;
  return (algorithms[algorithm].ops[op] & 3) == 0;
}

void FmCore::compute(int32_t *output, FmOpParams *params, int algorithm,
                     const uint8_t *waves, int32_t *fb_buf, int feedback_shift,
                     int feedback_shift2, int32_t *bus1, int32_t *bus2) {
  const int kLevelThresh = 1120;
  if (algorithm < 0 || algorithm >= 50) algorithm = 0;
  const FmAlgorithm alg = algorithms[algorithm];
  // The last feedback operator takes fb_buf[0..1] and feedback_shift, an earlier one fb_buf[2..3]
  // and feedback_shift2.
  int fb_ops = 0;
  for (int op = 0; op < 6; op++) fb_ops += (alg.ops[op] & 0xc0) == 0xc0;
  int fb_seen = 0;
  int32_t *const buses[2] = { bus1, bus2 };
  bool has_contents[3] = { true, false, false };
  for (int op = 0; op < 6; op++) {
    int flags = alg.ops[op];
    bool add = (flags & OUT_BUS_ADD) != 0;
    const bool fb_op = (flags & 0xc0) == 0xc0;
    const bool earlier = fb_op && fb_seen++ < fb_ops - 1;
    int32_t *const fbb = earlier ? fb_buf + 2 : fb_buf;
    const int fbs = earlier ? feedback_shift2 : feedback_shift;
    FmOpParams &param = params[op];
    int inbus = (flags >> 4) & 3;
    int outbus = flags & 3;
    int32_t *outptr = (outbus == 0) ? output : buses[outbus - 1];
    int32_t gain1 = param.gain[0];
    int32_t gain2 = param.gain[1];
    if (gain1 >= kLevelThresh || gain2 >= kLevelThresh) {
      if (!has_contents[outbus]) {
        add = false;
      }
      const bool fb = fb_op && fbs < 16;
      const int32_t *inptr = (inbus == 0 || !has_contents[inbus]) ? nullptr : buses[inbus - 1];
      if (param.gains != nullptr && waves[op] != FmOpKernel::kNoiseWave) {
        param.phase = FmOpKernel::compute_gains(outptr, inptr, param.phase, param.freq, param.gains, waves[op],
                                                fb ? fbb : nullptr, fbs, param.phase_resets, add);
        has_contents[outbus] = true;
        continue;
      }
      if (waves[op] == FmOpKernel::kNoiseWave) {
        FmOpKernel::compute_noise(outptr, param.phase, param.freq, gain1, gain2, &param.noise,
                                  &param.noise_count, param.noise_period, &param.noise_out, add);
      } else if (waves[op] != 0) {
        FmOpKernel::compute_wave(outptr, inptr, param.phase, param.freq, gain1, gain2, waves[op],
                                 fb ? fbb : nullptr, fbs, add);
      } else if (inptr == nullptr) {
        // todo: more than one op in a feedback loop
        if (fb) {
          // cout << op << " fb " << inbus << outbus << add << endl;
          FmOpKernel::compute_fb(outptr, param.phase, param.freq,
                                 gain1, gain2,
                                 fbb, fbs, add);
        } else {
          // cout << op << " pure " << inbus << outbus << add << endl;
          FmOpKernel::compute_pure(outptr, param.phase, param.freq,
                                   gain1, gain2, add);
        }
      } else {
        // cout << op << " normal " << inbus << outbus << " " << param.freq << add << endl;
        FmOpKernel::compute(outptr, inptr,
                            param.phase, param.freq, gain1, gain2, add);
      }
      has_contents[outbus] = true;
    } else if (!add) {
      has_contents[outbus] = false;
    }
    param.phase += param.freq << LG_N;
  }
}

}  // namespace msfa
