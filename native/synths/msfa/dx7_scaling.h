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

#ifndef SYNTH_DX7_SCALING_H_
#define SYNTH_DX7_SCALING_H_

// Changed for PocketTracker: the declarations of what dx7_scaling.cc keeps from dx7note.cc.

#include <stdint.h>

namespace msfa {

int32_t midinote_to_logfreq(int midinote);
// The pitch of one operator in Q24 log2 Hz, from the DX7's frequency parameters.
int32_t osc_freq(int midinote, int mode, int coarse, int fine, int detune);
// Velocity delta in microsteps (1/32 of an output-level step).
int ScaleVelocity(int velocity, int sensitivity);
// Rate delta in qRate units.
int ScaleRate(int midinote, int sensitivity);
// Level delta in output-level steps.
int ScaleLevel(int midinote, int break_pt, int left_depth, int right_depth, int left_curve, int right_curve);

extern const uint8_t pitchmodsenstab[8];

}  // namespace msfa

#endif  // SYNTH_DX7_SCALING_H_
