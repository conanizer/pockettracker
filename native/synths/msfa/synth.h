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

#ifndef __SYNTH_H
#define __SYNTH_H

// This may not be present on MSVC.
// See http://stackoverflow.com/questions/126279/c99-stdint-h-header-and-ms-visual-studio
#include <stdint.h>

// TODO(raph): move from fixed to variable N
#define LG_N 6
#define N (1 << LG_N)

// Changed for PocketTracker: the memory barrier is gone (nothing here uses it; its #warning stops
// MSVC, and its macOS header is deprecated).

// Changed for PocketTracker: std::min / std::max in place of the file's own, which a
// modern standard library makes ambiguous under the `using namespace std` of dx7note.cc and others.
#include <algorithm>
using std::min;
using std::max;

#ifdef __aarch64__
#define HAVE_NEON_INTRINSICS
#include <arm_neon.h>
static inline bool hasNeon() {
  return true;
}
#elif __ARM_NEON__
#define HAVE_NEON_INTRINSICS
#include <arm_neon.h>
// TODO: get this working (although maybe we don't even care about non-NEON ARM any more)
//#include <cpu-features.h>

static inline bool hasNeon() {
  return true;
  //return (android_getCpuFeatures() & ANDROID_CPU_ARM_FEATURE_NEON) != 0;
}
#else
static inline bool hasNeon() {
  return false;
}
#endif

#endif  // __SYNTH_H
