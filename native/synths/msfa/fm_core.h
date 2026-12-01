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

#ifndef __FM_CORE_H
#define __FM_CORE_H

#include <stdint.h>

// Changed for PocketTracker: in a namespace of its own.
namespace msfa {

struct FmOpParams {
  int32_t gain[2];
  int32_t freq;
  int32_t phase;
  // Changed for PocketTracker: the noise waveform's state. `freq` then counts the chip's steps.
  uint32_t noise;          // the shift register
  uint16_t noise_count;    // steps since the last read
  uint16_t noise_period;   // steps between reads
  uint8_t noise_out;       // the bit last read
  // Changed for PocketTracker: a gain for every sample of the block instead of the ramp, and the
  // samples where the phase restarts (bit i) — a chip's SSG-EG. Null for the ramp.
  const int32_t *gains;
  uint64_t phase_resets;
};

// Changed for PocketTracker: no state of its own — the two buses are the caller's scratch, N samples
// each — and a waveform per operator (0 = the sine). The algorithm is songcore's: the DX7's 32, then
// the four- and two-operator chips' (fm_patch.h). Up to two feedback loops: `fb_buf` holds 4 values,
// the last feedback operator takes `feedback_gain`, an earlier one `feedback_gain2`.
class FmCore {
 public:
  static void compute(int32_t *output, FmOpParams *params, int algorithm,
                      const uint8_t *waves, int32_t *fb_buf, int32_t feedback_gain,
                      int32_t feedback_gain2, int32_t *bus1, int32_t *bus2);
  // The operator writes into the output: a carrier.
  static bool carrier(int algorithm, int op);
};

}  // namespace msfa

#endif  // __FM_CORE_H
