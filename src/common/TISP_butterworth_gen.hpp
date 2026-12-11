// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cmath>
#include <cstdint>

namespace TISP {

namespace DSPLIB {

namespace detail {

constexpr double kPi = 3.14159265358979323846;

/* Largest number of second-order sections, ceil(8 / 2) for the highest order 8 */
constexpr uint32_t kButterworthGenMaxStages = 4U;

/* Coefficients per section, b0, b1, b2, a1, a2 */
constexpr uint32_t kButterworthGenNumCoeffsPerStage = 5U;

/* Filter type codes, the values of ButterworthFilterType; any other value designs the all-pass */
constexpr uint32_t kButterworthGenLowPass  = 0U;
constexpr uint32_t kButterworthGenHighPass = 1U;

/* Rounds a coefficient to float and back, the value the filter really uses */
inline double toFloat(double value) noexcept { return static_cast<double>(static_cast<float>(value)); }

/* Denominators 1 + a1 z^-1 + a2 z^-2 of all sections for the cutoff fc. A pole pair comes from s^2 + c s + 1 with
 * c = 2 sin(pi (2k + 1) / (2N)), K = tan(pi fc / fs). The first-order section (odd order) is stored after the pairs
 * with a2 = 0. */
inline void
designDenominators(uint32_t order, const double *pC, double fc, double fs, double *pA1, double *pA2) noexcept
{
   const double   K        = std::tan(kPi * fc / fs);
   const double   K2       = K * K;
   const uint32_t numPairs = order / 2U;

   for (uint32_t stage = 0U; stage < numPairs; stage++) {
      const double a0 = 1.0 + pC[stage] * K + K2;

      pA1[stage] = 2.0 * (K2 - 1.0) / a0;
      pA2[stage] = (1.0 - pC[stage] * K + K2) / a0;
   }

   if ((order % 2U) == 1U) {
      // first-order section, pole at s = -1
      pA1[numPairs] = (K - 1.0) / (K + 1.0);
      pA2[numPairs] = 0.0;
   }
}

/* Stores one pole pair section as float. The numerator is built from the denominator after it has been rounded to
 * float, not from the double precision one. With the numerator of the unrounded denominator, the DC gain (low-pass) or
 * the Nyquist gain (high-pass) would drift by the rounding of 1 + a1 + a2, which is large against 4 K^2 at a low
 * cutoff. Built from the rounded values, the gain stays 1 for the poles that are actually used. */
inline void storeStage(uint32_t filterType, double a1, double a2, float *pStage) noexcept
{
   const double a1q = toFloat(a1);
   const double a2q = toFloat(a2);
   double       b0  = 0.0;
   double       b1  = 0.0;
   double       b2  = 0.0;

   if (filterType == kButterworthGenLowPass) {
      // DC gain is 1: b0 + b1 + b2 = 1 + a1 + a2, with numerator (1, 2, 1)
      b0 = 0.25 * (1.0 + a1q + a2q);
      b1 = 2.0 * b0;
      b2 = b0;
   }
   else if (filterType == kButterworthGenHighPass) {
      // Nyquist gain is 1: b0 - b1 + b2 = 1 - a1 + a2, with numerator (1, -2, 1)
      b0 = 0.25 * (1.0 - a1q + a2q);
      b1 = -2.0 * b0;
      b2 = b0;
   }
   else { // all-pass, numerator is the reversed denominator
      b0 = a2q;
      b1 = a1q;
      b2 = 1.0;
   }

   pStage[0] = static_cast<float>(b0);
   pStage[1] = static_cast<float>(b1);
   pStage[2] = static_cast<float>(b2);
   pStage[3] = static_cast<float>(a1q);
   pStage[4] = static_cast<float>(a2q);
}

/* Stores the first-order section as a biquad with b2 = a2 = 0 */
inline void storeFirstOrderStage(uint32_t filterType, double a1, float *pStage) noexcept
{
   const double a1q = toFloat(a1);
   double       b0  = 0.0;
   double       b1  = 0.0;

   if (filterType == kButterworthGenLowPass) {
      b0 = 0.5 * (1.0 + a1q); // DC gain is 1
      b1 = b0;
   }
   else if (filterType == kButterworthGenHighPass) {
      b0 = 0.5 * (1.0 - a1q); // Nyquist gain is 1
      b1 = -b0;
   }
   else { // all-pass
      b0 = a1q;
      b1 = 1.0;
   }

   pStage[0] = static_cast<float>(b0);
   pStage[1] = static_cast<float>(b1);
   pStage[2] = 0.0F;
   pStage[3] = static_cast<float>(a1q);
   pStage[4] = 0.0F;
}

} /* namespace detail */

/**
 * @brief Designs an N-th order Butterworth filter as a cascade of ceil(N/2) second-order sections.
 *
 * @details Bilinear transform with pre-warped cutoff, calculated in double precision and stored as float in the
 *          DSPLIB_cascadeBiquad coefficient layout (b0, b1, b2, a1, a2 per stage). For odd N the last stage is
 *          first-order (b2 = a2 = 0). The cutoff is used as given: the caller checks its range and that the float
 *          coefficients are stable.
 *
 * @param[in]  order       Filter order, 1 to 8.
 * @param[in]  cutoff      Cutoff in Hz, 0 < cutoff < sampleRate / 2.
 * @param[in]  sampleRate  Sample rate in Hz.
 * @param[in]  filterType  0 low-pass, 1 high-pass, 2 all-pass (the ButterworthFilterType values).
 * @param[out] pCoeffs     Caller-allocated buffer of ceil(order / 2) x 5 floats.
 */
inline void
butterworthGen(uint32_t order, double cutoff, double sampleRate, uint32_t filterType, float *pCoeffs) noexcept
{
   double         c[detail::kButterworthGenMaxStages]  = {};
   double         a1[detail::kButterworthGenMaxStages] = {};
   double         a2[detail::kButterworthGenMaxStages] = {};
   const uint32_t numPairs                             = order / 2U;

   for (uint32_t stage = 0U; stage < numPairs; stage++) {
      c[stage] =
          2.0 * std::sin(detail::kPi * static_cast<double>((2U * stage) + 1U) / (2.0 * static_cast<double>(order)));
   }

   detail::designDenominators(order, c, cutoff, sampleRate, a1, a2);

   for (uint32_t stage = 0U; stage < numPairs; stage++) {
      detail::storeStage(filterType, a1[stage], a2[stage], &pCoeffs[stage * detail::kButterworthGenNumCoeffsPerStage]);
   }

   if ((order % 2U) == 1U) {
      detail::storeFirstOrderStage(filterType, a1[numPairs],
                                   &pCoeffs[numPairs * detail::kButterworthGenNumCoeffsPerStage]);
   }
}

} /* namespace DSPLIB */

} /* namespace TISP */
