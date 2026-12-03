#pragma once

#include "thru_bore_parameters.h"
#include "thru_bore_spectrum.h"
#include "thru_table_tables.h"
#include <cstdint>

namespace s3g_thru_bore {

class Instrument {
public:
    void reset() {
        // A reader cannot reach history from the previous note.
        filled_=0;
        frame_=0;
        reflection_=radiation_=dcIn_=dcOut_=pressure_=0;
        jetAmount_=jetPressure_=jetTone_=0;
        spectrum_.reset();
        spectralAmount_=spectralTarget_=0;
        position=0;
        laneOutput={};
    }

    void setPatchRange(int first,int last) {first_=first;last_=last;}

    std::array<float,2> tick(const Program& program, const Gesture& gesture,
                            float stack, float hz,
                            float rate, float laneSlewMs,
                            const float (&gains)[4],
                            std::uint32_t seed) {
        if(!filled_) {
            noise_=seed?seed:1u;
            distance_=rate/(2*std::clamp(hz,8.f,rate*.2f));
            position=std::clamp(stack, float(first_), float(last_));
        }
        if((frame_++&(Spectrum::controlPeriod-1u))==0) {
            const float target=std::clamp(stack,float(first_),float(last_));
            const float slew=std::clamp(16000.f/(rate*std::max(4.f,laneSlewMs)),0.f,1.f);
            position+=(target-position)*slew;
            const int lower=int(position),upper=std::min(last_,lower+1);
            blend_=position-float(lower);
            lower_=lower;
            upper_=upper;

            std::array<float,fields> value;
            for(int field=0;field<fields;++field) {
                const float a=program.patches[lower].v[field];
                value[field]=a+(program.patches[upper].v[field]-a)*blend_;
            }
            const float rollOffset=(gesture[roll]-.5f)*.8f;
            const float tiltOffset=(gesture[tilt]-.5f)*.7f;
            const float stiffness=std::clamp(value[reed]*.01f+rollOffset,0.f,1.f);
            const float tubeShape=std::clamp(value[tube]*.01f+tiltOffset,0.f,1.f);
            const float closing=std::clamp(value[bell]*.01f+gesture[closure],0.f,1.f);
            const float damping=value[loss]*.01f;
            spectralTarget_=value[spectralMix]*.01f;
            const float pressureOffset=gesture[breath]-neutral[breath];
            const float expression=pressureOffset/(pressureOffset<0?neutral[breath]:1-neutral[breath]);
            const auto& pitchTable=s3g_thru_table::Library::get();
            octaveTarget_=value[octave]==0?1.f:pitchTable.pitchRatio(12.f*value[octave]);
            const float bend=value[breathBend]==0?1.f:pitchTable.pitchRatio(value[breathBend]*expression);
            const float bentHz=hz*octaveTarget_*bend;
            spectralPitchTarget_=std::clamp(bentHz,8.f,rate*.2f)/rate;
            if(spectralTarget_>1e-5f||spectralAmount_>1e-5f) {
                spectrum_.prepare(value,gesture,rate,filled_?spectralPitch_:spectralPitchTarget_,
                    tubeShape,closing,seed,filled_?octaveRatio_:octaveTarget_);
            }
            jetTarget_=value[jetMix]*.01f;
            jetEdge_=.12f+.23f*stiffness;
            jetFilter_=std::clamp(6.283185f*bentHz/rate*(1.2f+.65f*tubeShape+.55f*gesture[breath]),
                .002f,.85f);
            jetLoss_=(.988f-.12f*damping)*(1-.22f*closing);
            opening_=.39f+.20f*stiffness;
            reedSlope_=.57f+.36f*stiffness;
            reflectionGain_=(.985f-.24f*damping)*(1-.17f*closing);
            reflectionFilter_=.15f+.80f*tubeShape;
            radiationTarget_=.014f+(.34f+.58f*tubeShape)*(1-.92f*closing);
            bellGainTarget_=1-.86f*closing;
            const float baseAir=value[air]*.01f;
            const float turn=(gesture[yaw]-.5f)*2.f;
            airTarget_=baseAir+.85f*turn*(turn<0.f?baseAir:1.f-baseAir);
            widthTarget_=value[width]*.005f;
            distanceTarget_=std::clamp(rate/(2*std::clamp(bentHz,8.f,rate*.2f))
                    -(1-reflectionFilter_)/reflectionFilter_,2.f,float(buffer_.size()-2));
            glideCoefficient_=std::clamp(1000.f/(rate*std::max(2.f,value[glide])),0.f,1.f);
            const float flow=gesture[breath]*(.70f+value[drive]*.007f);
            pressureTarget_=flow/(1+.63f*flow);
            gainTarget_=gains[lower]+(gains[upper]-gains[lower])*blend_;
            if(!filled_) {
                radiationFilter_=radiationTarget_;bellGain_=bellGainTarget_;width_=widthTarget_;
                gain_=gainTarget_;air_=airTarget_;jetAmount_=jetTarget_;
                spectralAmount_=spectralTarget_;spectralPitch_=spectralPitchTarget_;
                octaveRatio_=octaveTarget_;
                if(value[breathBend]!=0||value[octave]!=0)distance_=distanceTarget_;
            }
        }

        const float slew=200.f/rate;
        pressure_+=(pressureTarget_-pressure_)*slew;
        bellGain_+=(bellGainTarget_-bellGain_)*slew;
        radiationFilter_+=(radiationTarget_-radiationFilter_)*slew;
        width_+=(widthTarget_-width_)*slew;
        gain_+=(gainTarget_-gain_)*slew;
        air_+=(airTarget_-air_)*slew;
        distance_+=(distanceTarget_-distance_)*glideCoefficient_;

        const float delayed=read(distance_);
        reflection_+=reflectionFilter_*(delayed-reflection_);
        noise_^=noise_<<13;
        noise_^=noise_>>17;
        noise_^=noise_<<5;
        const float turbulence=float(noise_>>8)*(1.f/8388608.f)-1.f;
        const float mouth=pressure_*(1+(.012f+.13f*air_)*turbulence);
        const float pressureDifference=-reflectionGain_*reflection_-mouth;
        // A closing reed reflects more as the pressure difference increases.
        const float opening=std::clamp(opening_-reedSlope_*pressureDifference,.04f,1.f);
        float excitation=mouth+pressureDifference*opening;
        jetAmount_+=(jetTarget_-jetAmount_)*slew;
        if(jetAmount_>1e-5f) {
            // The returning bore wave deflects the air jet at the labium.
            // Breath controls the small-signal gain. Saturation limits the
            // oscillation, and asymmetry lets the jet excite even harmonics.
            const float returning=-reflection_;
            const float square=returning*returning;
            const float jet=jetLoss_*(.80f+.92f*pressure_)
                *(returning+jetEdge_*square)/(1+1.6f*square);
            jetPressure_+=(pressure_-jetPressure_)*(48.f/rate);
            const float chiff=std::max(0.f,pressure_-jetPressure_);
            const float jetNoise=turbulence*(pressure_*(.012f+.055f*air_)+chiff*(.17f+.32f*air_));
            excitation+=(jet+jetNoise-excitation)*jetAmount_;
        } else {
            jetPressure_=pressure_;
        }
        buffer_[write_]=std::clamp(excitation,-1.5f,1.5f);
        write_=(write_+1u)&mask;
        filled_=std::min(filled_+1u,mask);

        const float wave=delayed-dcIn_+.995f*dcOut_;
        dcIn_=delayed;
        dcOut_=std::abs(wave)>1e-15f?wave:0.f;
        radiation_+=radiationFilter_*(wave-radiation_);
        float tone=radiation_;
        if(jetAmount_>1e-5f) {
            jetTone_+=jetFilter_*(radiation_-jetTone_);
            tone+=(jetTone_-tone)*jetAmount_;
        } else {
            jetTone_=radiation_;
        }
        float output=1.65f*tone+(.46f-.33f*jetAmount_)*turbulence*air_*pressure_;
        float side=width_*(.30f*(wave-radiation_)+.14f*turbulence*pressure_*air_);
        spectralAmount_+=(spectralTarget_-spectralAmount_)*slew;
        octaveRatio_+=(octaveTarget_-octaveRatio_)*glideCoefficient_;
        if(spectralTarget_>1e-5f||spectralAmount_>1e-5f) {
            spectralPitch_+=(spectralPitchTarget_-spectralPitch_)*glideCoefficient_;
            const float noiseLevel=pressure_*(.10f+.46f*air_+.07f*jetAmount_);
            const auto wet=spectrum_.tick(output,spectralPitch_,turbulence,noiseLevel,octaveRatio_);
            output+=(wet[0]-output)*spectralAmount_;
            side+=(wet[1]-side)*spectralAmount_;
        } else {
            spectralPitch_=spectralPitchTarget_;
        }
        const float gain=bellGain_*gain_;
        output*=gain;
        side*=gain;
        const float center=output/(1+.35f*std::abs(output));
        laneOutput={};
        laneOutput[lower_]=center*(1-blend_);
        laneOutput[upper_]+=center*blend_;
        return {center+side,center-side};
    }

    float position=0;
    std::array<float,4> laneOutput{};

private:
    static constexpr unsigned size=4096,mask=size-1;
    std::array<float,size> buffer_{};
    unsigned write_=0,filled_=0,frame_=0;
    std::uint32_t noise_=1;
    int first_=0,last_=3,lower_=0,upper_=0;
    float blend_=0;
    float distance_=2,distanceTarget_=2,glideCoefficient_=1;
    float pressure_=0,pressureTarget_=0,opening_=.5f,reedSlope_=.8f,reflectionGain_=.9f,reflectionFilter_=.5f;
    float jetAmount_=0,jetTarget_=0,jetPressure_=0,jetEdge_=0,jetLoss_=0;
    float jetTone_=0,jetFilter_=0;
    Spectrum spectrum_{};
    float octaveRatio_=1,octaveTarget_=1;
    float spectralAmount_=0,spectralTarget_=0,spectralPitch_=0,spectralPitchTarget_=0;
    float reflection_=0,radiation_=0,dcIn_=0,dcOut_=0,air_=0,airTarget_=0;
    float radiationFilter_=0,radiationTarget_=0,bellGain_=1,bellGainTarget_=1;
    float width_=0,widthTarget_=0,gain_=1,gainTarget_=1;

    float read(float delay)const {
        const unsigned whole=unsigned(delay);
        if(whole>filled_)return 0.f;
        const float a=buffer_[(write_-whole)&mask];
        const float b=whole<filled_?buffer_[(write_-whole-1u)&mask]:0.f;
        return a+(delay-float(whole))*(b-a);
    }
};
}
