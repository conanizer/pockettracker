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

#include <stdint.h>

// Changed for PocketTracker: in a namespace of its own.
namespace msfa {

class FmOpKernel {
 public:
  // gain1 and gain2 represent linear step: gain for sample i is
  // gain1 + (1 + i) / 64 * (gain2 - gain1)

  // This is the basic FM operator. No feedback.
  static void compute(int32_t *output, const int32_t *input,
                      int32_t phase0, int32_t freq,
                      int32_t gain1, int32_t gain2, bool add);
  
  // This is a sine generator, no feedback.
  static void compute_pure(int32_t *output, int32_t phase0, int32_t freq,
                           int32_t gain1, int32_t gain2, bool add);

  // One op with feedback, no add.
  static void compute_fb(int32_t *output, int32_t phase0, int32_t freq,
                         int32_t gain1, int32_t gain2,
                         int32_t *fb_buf, int fb_gain, bool add);

  // Changed for PocketTracker: any waveform but the sine (songcore::FmWave), with an input or none
  // (null), with feedback or none (null). Plain C.
  static void compute_wave(int32_t *output, const int32_t *input,
                           int32_t phase0, int32_t freq,
                           int32_t gain1, int32_t gain2, int wave,
                           int32_t *fb_buf, int fb_shift, bool add);

  // Changed for PocketTracker: songcore's FM_NOISE — the OPM's shift register, stepped once for each
  // whole cycle the phase passes (`freq` = the chip's steps a sample) and read every `period` steps;
  // a sign at full `gain`. No input, no feedback.
  static const int kNoiseWave = 12;

  // Changed for PocketTracker: one waveform's value at `phase` (Q24 a cycle), for a voice that builds
  // its own phases (the OPL's rhythm drums).
  static int32_t wave_at(int wave, int32_t phase);

  // Changed for PocketTracker: any waveform with a gain per sample, the phase restarting at 0 on the
  // samples set in `resets`; input and feedback as compute_wave. Returns the phase after the block.
  static int32_t compute_gains(int32_t *output, const int32_t *input, int32_t phase0, int32_t freq,
                               const int32_t *gains, int wave, int32_t *fb_buf, int fb_shift,
                               uint64_t resets, bool add);
  static void compute_noise(int32_t *output, int32_t phase0, int32_t freq,
                            int32_t gain1, int32_t gain2, uint32_t *lfsr, uint16_t *count,
                            uint16_t period, uint8_t *out, bool add);
};

}  // namespace msfa
