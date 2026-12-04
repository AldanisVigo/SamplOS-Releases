// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Control-thread-only WAV decoding. Never call from the audio callback.
#include "opensampl/arrangement_audio_mixer.h"
#include "opensampl/wav_stream_reader.h"
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>

namespace opensampl_arrangement {
inline uint16_t wav16(const unsigned char* p) { return uint16_t(p[0]) | (uint16_t(p[1])<<8); }
inline uint32_t wav32(const unsigned char* p) { return uint32_t(wav16(p)) | (uint32_t(wav16(p+2))<<16); }
// Supports mono/stereo PCM and float WAV, including WAVE_FORMAT_EXTENSIBLE.
// Returns false without changing output on unsupported or malformed input.
inline bool describeWav(const std::string& path, opensampl_stream::WavDescriptor& output,
                        const char** error=nullptr) {
    if (error) *error = "INVALID OR UNSUPPORTED WAV";
    std::ifstream f(path,std::ios::binary);
    if(!f) { if (error) *error = "WAV FILE UNAVAILABLE"; return false; }
    unsigned char header[12];
    if(!f.read(reinterpret_cast<char*>(header),12) ||
       std::memcmp(header,"RIFF",4)!=0 || std::memcmp(header+8,"WAVE",4)!=0)return false;
    // Some factory WAVs insert metadata without updating the RIFF size.
    // Bound every chunk by the actual file length, including the data payload.
    f.seekg(0, std::ios::end);
    const auto size = f.tellg();
    if (size < 12) return false;
    const auto fileEnd = uint64_t(size);
    f.seekg(12, std::ios::beg);
    uint64_t cursor=12;
    uint16_t format=0,channels=0,bits=0,blockAlign=0;
    uint32_t sampleRate=0;
    uint64_t dataOffset=0,dataBytes=0;
    bool haveFmt=false,haveData=false;
    while(cursor+8<=fileEnd) {
        unsigned char chunk[8];
        if(!f.read(reinterpret_cast<char*>(chunk),8))return false;
        const uint32_t length=wav32(chunk+4);
        const uint64_t end = cursor + 8 + uint64_t(length);
        if (end > fileEnd) return false;
        // Some exporters omit the pad byte after the last odd-sized chunk.
        const uint64_t next = end < fileEnd ? end + (length & 1u) : end;
        if(std::memcmp(chunk,"fmt ",4)==0 && !haveFmt) {
            if(length<16 || length>4096)return false;
            unsigned char fmt[40] {};
            if (!f.read(reinterpret_cast<char*>(fmt), std::min<uint32_t>(length, sizeof(fmt)))) return false;
            format=wav16(fmt);channels=wav16(fmt+2);sampleRate=wav32(fmt+4);
            blockAlign=wav16(fmt+12);bits=wav16(fmt+14);
            if (format == 0xfffe) {
                constexpr unsigned char subformatSuffix[] =
                    {0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
                if (length < sizeof(fmt) || wav16(fmt + 16) < 22 ||
                    uint32_t(wav16(fmt + 16)) + 18 > length ||
                    wav16(fmt + 18) > bits ||
                    std::memcmp(fmt + 26, subformatSuffix, sizeof(subformatSuffix))) return false;
                format = wav16(fmt + 24);
            }
            haveFmt=true;
        } else if(std::memcmp(chunk,"data",4)==0 && !haveData) {
            dataOffset=cursor+8;dataBytes=length;haveData=true;
        }
        // Playback only needs fmt and data. Some files leave out the
        // alignment byte before trailing metadata after odd-sized audio.
        // Check the audio payload against the file size below.
        if (haveFmt && haveData) break;
        f.seekg(static_cast<std::streamoff>(next),std::ios::beg);
        if(!f)return false;
        cursor=next;
    }
    if(!haveFmt || !haveData || (format!=1 && format!=3) || (channels!=1 && channels!=2) ||
       sampleRate<8000 || sampleRate>384000 ||
       !(bits==8 || bits==16 || bits==24 || bits==32) || (format==3 && bits!=32) ||
       blockAlign!=channels*(bits/8) || dataBytes%blockAlign!=0)return false;
    if (!dataBytes) return false;
    output = {path, dataOffset, dataBytes, format, channels, bits, blockAlign, sampleRate};
    if (error) *error = nullptr;
    return true;
}

inline bool loadWavAsset(const std::string& path, AudioAsset& output,
                         size_t maxFrames=48000u*60u*30u, const char** error=nullptr) {
    opensampl_stream::WavDescriptor descriptor;
    if (!describeWav(path, descriptor, error)) return false;
    const uint64_t count = descriptor.frames();
    if (count > maxFrames || count > std::numeric_limits<size_t>::max()/2) {
        if (error) *error = "WAV EXCEEDS ARRANGER SIZE LIMIT";
        return false;
    }
    const auto [pathName, dataOffset, dataBytes, format, channels, bits, blockAlign, sampleRate] = descriptor;
    if (error) *error = "INVALID OR UNSUPPORTED WAV";
    std::ifstream f(pathName, std::ios::binary);
    f.clear();f.seekg(static_cast<std::streamoff>(dataOffset),std::ios::beg);
    if(!f)return false;
    AudioAsset result;result.sampleRate=int(sampleRate);
    result.interleavedStereo.resize(size_t(count)*2);
    unsigned char sample[4];
    for(size_t i=0;i<size_t(count);++i) {
        float values[2]={};
        for(unsigned c=0;c<channels;++c) {
            if(!f.read(reinterpret_cast<char*>(sample),bits/8))return false;
            float value=0.f;
            if(format==3) {
                const uint32_t raw=wav32(sample);
                std::memcpy(&value,&raw,4);
                if(!std::isfinite(value))return false;
            } else if(bits==8) value=float(int(sample[0])-128)/128.f;
            else if(bits==16) value=float(int16_t(wav16(sample)))/32768.f;
            else if(bits==24) {
                int32_t v=int32_t(uint32_t(sample[0]) | (uint32_t(sample[1])<<8) | (uint32_t(sample[2])<<16));
                if(v&0x800000)v|=~0xffffff;
                value=float(v)/8388608.f;
            } else value=float(int32_t(wav32(sample)))/2147483648.f;
            values[c]=value;
        }
        result.interleavedStereo[i*2]=values[0];
        result.interleavedStereo[i*2+1]=channels==1?values[0]:values[1];
    }
    output=std::move(result);
    if (error) *error = nullptr;
    return true;
}
} // namespace opensampl_arrangement
