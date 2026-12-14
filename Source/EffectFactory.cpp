/**
    bespoke synth, a software modular synthesizer
    Copyright (C) 2021 Ryan Challinor (contact: awwbees@gmail.com)

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/
//
//  EffectFactory.cpp
//  Bespoke
//
//  Created by Ryan Challinor on 12/1/14.
//
//

#include "EffectFactory.h"

#include "BitcrushEffect.h"
#include "DelayEffect.h"
#include "BiquadFilterEffect.h"
#include "DistortionEffect.h"
//#include "Stutter.h"
#include "TremoloEffect.h"
#include "Compressor.h"
#include "NoiseEffect.h"
#include "GateEffect.h"
//#include "ReverbEffect.h"
#include "Muter.h"
#include "Pumper.h"
#include "LiveGranulator.h"
#include "DCRemoverEffect.h"
#include "FreeverbEffect.h"
#include "EQEffect.h"
//#include "AudioUnitEffect.h"
#include "PitchShiftEffect.h"
#include "ButterworthFilterEffect.h"
#include "GainStageEffect.h"
#include "DJFilterEffect.h"

#define REGISTER_EFFECT(class, name) Register(#name, &(class ::Create), class ::kModuleSaveStateRev);

EffectFactory::EffectFactory()
{
   REGISTER_EFFECT(BitcrushEffect, bitcrush);
   REGISTER_EFFECT(DelayEffect, delay);
   REGISTER_EFFECT(DJFilterEffect, djfilter);
   REGISTER_EFFECT(BiquadFilterEffect, biquad);
   REGISTER_EFFECT(DistortionEffect, distortion);
   //Register("stutter", &(Stutter::Create));   stutter is now a standalone module as StutterControl
   REGISTER_EFFECT(TremoloEffect, tremolo);
   REGISTER_EFFECT(Compressor, compressor);
   REGISTER_EFFECT(NoiseEffect, noisify);
   REGISTER_EFFECT(GateEffect, gate);
   //Register("reverb", &(ReverbEffect::Create));
   REGISTER_EFFECT(Muter, muter);
   REGISTER_EFFECT(Pumper, pumper);
   REGISTER_EFFECT(LiveGranulator, granulator);
   REGISTER_EFFECT(DCRemoverEffect, dcremover);
   REGISTER_EFFECT(FreeverbEffect, freeverb);
   REGISTER_EFFECT(EQEffect, basiceq);
   //Register("audiounit", &(AudioUnitEffect::Create));
   REGISTER_EFFECT(PitchShiftEffect, pitchshift);
   //Register("formant", &(FormantFilterEffect::Create));
   REGISTER_EFFECT(ButterworthFilterEffect, butterworth);
   REGISTER_EFFECT(GainStageEffect, gainstage);
}

void EffectFactory::Register(std::string type, CreateEffectFn creator, int saveStateRev)
{
   EffectInfo info;
   info.mCreatorFn = creator;
   info.mSaveStateRev = saveStateRev;
   mFactoryMap[type] = info;
}

IAudioEffect* EffectFactory::MakeEffect(std::string type)
{
   if (type == "eq") //fix up old save data
      type = "basiceq";

   auto iter = mFactoryMap.find(type);
   if (iter != mFactoryMap.end())
   {
      IAudioEffect* effect = iter->second.mCreatorFn();
      //catches an effect that overrides GetModuleSaveStateRev() without also declaring kModuleSaveStateRev (or the other way around)
      assert(effect == nullptr || effect->GetModuleSaveStateRev() == iter->second.mSaveStateRev);
      return effect;
   }
   return nullptr;
}

int EffectFactory::GetEffectSaveStateRev(std::string type)
{
   if (type == "eq") //fix up old save data
      type = "basiceq";

   auto iter = mFactoryMap.find(type);
   if (iter != mFactoryMap.end())
      return iter->second.mSaveStateRev;
   return -1;
}

std::vector<std::string> EffectFactory::GetSpawnableEffects()
{
   std::vector<std::string> effects;
   for (auto iter = mFactoryMap.begin(); iter != mFactoryMap.end(); ++iter)
      effects.push_back(iter->first);
   sort(effects.begin(), effects.end());
   return effects;
}
