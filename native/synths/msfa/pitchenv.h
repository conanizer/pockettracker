/*
 * Copyright 2013 Google Inc.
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

#ifndef __PITCHENV_H
#define __PITCHENV_H

#include <stdint.h>

// Changed for PocketTracker: in a namespace of its own.
namespace msfa {

// Computation of the DX7 pitch envelope

class PitchEnv {
 public:
  // The rates and levels arrays are calibrated to match the Dx7 parameters
  // (ie, value 0..99).
  // Changed for PocketTracker: the rate per envelope rather than one for the program; `speed`
  // multiplies every rate.
  void set(const int rates[4], const int levels[4], double sample_rate, double speed = 1.0);

  // Result is in Q24/octave
  int32_t getsample();

  void keydown(bool down);
 private:
  int unit_;
  int rates_[4];
  int levels_[4];
  int32_t level_;
  int targetlevel_;
  bool rising_;
  int ix_;
  int inc_;

  bool down_;

  void advance(int newix);
};

}  // namespace msfa

#endif  // __PITCHENV_H

