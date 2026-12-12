/* Hardware-only PCM adapter checks: arithmetic reference uses decimal
 * divisors/moduli, independently of the implementation's shifts/masks. */
#define ARCADE_HOST_NO_MAIN
#include "../host.c"
static void require(int ok,const char *message){if(!ok){fprintf(stderr,"PCM: %s\n",message);exit(1);}}
int main(void)
{
    unsigned address,value,voice,n,sample,sub,checks=0;
    uint32_t reference_phase[3];
    int16_t actual[ARCADE_AUDIO_SAMPLES];
    static const uint32_t powers[]={1,16,256,4096,65536};
    for(address=0;address<16;++address)for(value=0;value<256;++value){
        memset(arcade_game.audio.presented_registers,0,16);arcade_game.audio.presented_registers[address]=(uint8_t)value;
        for(voice=0;voice<3;++voice){
            unsigned base=voice*5;uint32_t expected=0;
            if(address>=base&&address<base+5&&(voice==0||address!=base))expected=(value%16)*powers[address-base];
            require(arcade_host_frequency((uint8_t)voice)==expected,"frequency nibble placement/high-bit masking");++checks;
        }
    }
    for(n=0;n<64;++n){
        uint32_t frequency[3];
        unsigned volume[3],waveform[3];
        for(address=0;address<16;++address)arcade_game.audio.presented_registers[address]=(uint8_t)(n*37+address*19);
        for(voice=0;voice<3;++voice){
            unsigned base=voice*5;
            arcade_game.audio.presented_waveform[voice]=(uint8_t)(n+voice*85);
            waveform[voice]=arcade_game.audio.presented_waveform[voice]%8;
            volume[voice]=arcade_game.audio.presented_registers[base+5]%16;
            frequency[voice]=voice==0?arcade_game.audio.presented_registers[0]%16:0;
            for(address=1;address<5;++address)frequency[voice]+=(arcade_game.audio.presented_registers[base+address]%16)*powers[address];
            reference_phase[voice]=1048575u-n*197u-voice;
            arcade_host_phase[voice]=reference_phase[voice];
        }
        arcade_host_pcm(actual);
        for(sample=0;sample<ARCADE_AUDIO_SAMPLES;++sample){
            int expected=0;
            for(sub=0;sub<2;++sub)for(voice=0;voice<3;++voice){
                unsigned index;
                reference_phase[voice]=(reference_phase[voice]+frequency[voice])%1048576u;
                index=waveform[voice]*32+reference_phase[voice]/32768u;
                expected+=((int)(arcade_sound_wavetable[index]%16)-8)*(int)volume[voice]*32;
            }
            require(actual[sample]==expected,"PCM waveform/volume/phase/averaging");++checks;
        }
        for(voice=0;voice<3;++voice)require(arcade_host_phase[voice]==reference_phase[voice],"oscillator continuity");
    }
    memset(arcade_game.audio.presented_registers,0,16);arcade_host_pcm(actual);
    for(sample=0;sample<ARCADE_AUDIO_SAMPLES;++sample)require(actual[sample]==0,"zero volume silence");
    printf("PASS: %u PCM frequency/sample checks, phase continuity and zero-volume silence\n",checks);
    return 0;
}
