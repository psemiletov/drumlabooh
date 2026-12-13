/*
Peter Semiletov, 2023-26
*/


#ifndef DSP_H
#define DSP_H

//#define _USE_MATH_DEFINES

#include <cmath>
#include <limits>
#include <iostream>
#include <vector>
#include <algorithm>


#ifndef M_PI
    #define M_PI 3.14159265358979323846
#endif


//#define LUT_SIZE 1024
//extern float sin_lut[LUT_SIZE];
//void init_lut();

extern float db_scale;

inline float db2lin (float db)
{
  return (float) exp (db * db_scale);
}


void init_db();



///
/*
inline bool float_greater_than (float a, float b)
{
  return (a - b) > ( (std::fabs(a) < std::fabs(b) ? std::fabs(b) : std::fabs(a)) * std::numeric_limits<float>::epsilon() );
}


inline bool float_less_than (float a, float b)
{
  return (b - a) > ( (std::fabs(a) < std::fabs(b) ? std::fabs(b) : std::fabs(a)) * std::numeric_limits<float>::epsilon() );
}


inline bool float_equal (float x, float y)
{
  return std::abs(x - y) <= std::numeric_limits<double>::epsilon() * std::abs(x);
}
*/

inline float scale_val (float val, float from_min, float from_max, float to_min, float to_max)
{
  return (val - from_min) * (to_max - to_min) / (from_max - from_min) + to_min;
}


//sin/cos panner, law: -3 dB
//equal power panning
#define PANMODE01 1
inline void pan_sincos (float &l, float& r, float p)
{
  float pan = 0.5f * static_cast<float>(M_PI) * p;
  l = std::cos (pan);
  r = std::sin (pan);
}


//square root panner, law: -3 dB
#define PANMODE02 2
inline void pan_sqrt (float &l, float& r, float p)
{
  l = std::sqrt (1.0f - p);
  r = std::sqrt (p);
}


//linear panner, law: 0 dB
#define PANMODE03 3
/*inline void pan_linear0 (float &l, float& r, float p)
{
  l = 0.5f + (1.0f - p);
  r = 0.5f + p;
}*/

inline void pan_linear0 (float &l, float &r, float p)
{
  l = std::min (1.0f, 2.0f * (1.0f - p));
  r = std::min (1.0f, 2.0f * p);
}


//linear panner, law: -6 dB
#define PANMODE04 4
inline void pan_linear6 (float &l, float& r, float p)
{
  l = 1.0f - p;
  r = p;
}

//power panner, law: -4.5 dB
#define PANMODE05 5
#define MYHALF_PI 1.57079637f

inline void pan_powsin_45 (float &l, float &r, float p)
{
  l = std::pow (std::sin ((1.0f - p) * MYHALF_PI), 1.5f);
  r = std::pow (std::sin (p * MYHALF_PI), 1.5f);
}


//power panner, law: -6 dB
#define PANMODE06 6
inline void pan_powsin_6(float &l, float &r, float p)
{
  l = std::pow (std::sin ((1.0f - p) * MYHALF_PI), 2.0f);
  r = std::pow (std::sin (p * MYHALF_PI), 2.0f);
  
}


constexpr float norm_1_3_db = 0.8609938f; // powf (10.0f, -1.3f / 20.0f)

//sinus panner, law: -1.3 dB
#define PANMODE07 7
inline void pan_sin_1_3 (float &l, float &r, float p) 
{
 // Вычисление амплитуд для левого и правого каналов
  float left = std::sin ((1.0f - p) * MYHALF_PI);
  float right = std::sin (p * MYHALF_PI);

 // Найдем максимальное значение из амплитуд для нормализации
  float max_amp = std::max (fabs(left), fabs (right));

  if (max_amp == 0.0f) 
     {
      l = 0.0f;
      r = 0.0f;
     }
  else 
      {
       // Нормализация амплитуд с учетом -1.3 dB
       //float norm_factor = powf (10.0f, -1.3f / 20.0f) / max_amp;
       float norm_factor = norm_1_3_db / max_amp;


       l = left * norm_factor;
       r = right * norm_factor;
     }
}

float warmify (float x, float warmth);
//float hardLimit (float input);

inline float hardLimit (float input)
{
  constexpr float thr = 7.943282f; // 10^(18/20)

  if (std::isnan (input))
     return 0.0f;

  return std::clamp (input, -thr, thr);
}

#endif
