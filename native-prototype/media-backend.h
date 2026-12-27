#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#if defined(_WIN32)
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#endif
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <vector>
#include <array>
#include <algorithm>
#include <stdexcept>
#include <sstream>
#include <cstring>
#include <atomic>

#if defined(_WIN32)
// Host-owned media backend. Native event selection is separate from decoding.
// Windows Media Foundation decodes the user's enhanced H264/AAC files directly;
// no generated multi-gigabyte RGB caches or external player process is needed.
template<class T> struct MediaPtr {
 T* value=nullptr;~MediaPtr(){if(value)value->Release();}
 MediaPtr()=default;MediaPtr(const MediaPtr&)=delete;MediaPtr& operator=(const MediaPtr&)=delete;
 T* operator->()const{return value;}T** put(){if(value)value->Release();value=nullptr;return &value;}
};
inline void mediaRequire(HRESULT result,const char* operation){if(FAILED(result)){std::ostringstream text;text<<operation<<" (0x"<<std::hex<<uint32_t(result)<<")";throw std::runtime_error(text.str());}}
struct MediaFoundation {
 bool com=false,started=false;
 MediaFoundation(){const auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);com=SUCCEEDED(hr);if(FAILED(hr)&&hr!=RPC_E_CHANGED_MODE)mediaRequire(hr,"Initialize media COM");const auto mf=MFStartup(MF_VERSION);if(FAILED(mf)){if(com)CoUninitialize();mediaRequire(mf,"Initialize movie decoder");}started=true;}
 ~MediaFoundation(){if(started)MFShutdown();if(com)CoUninitialize();}
};
struct EnhancedMovie {
 MediaFoundation runtime;MediaPtr<IMFSourceReader> reader;
 uint32_t width=0,height=0,audioRate=0,audioChannels=0;LONGLONG duration=0,timestamp=0;bool ended=false;
 std::vector<uint8_t> pixels;
 static void openReader(const std::filesystem::path& path,MediaPtr<IMFSourceReader>& out,bool video){MediaPtr<IMFAttributes> attributes;mediaRequire(MFCreateAttributes(attributes.put(),2),"Create movie attributes");if(video)mediaRequire(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE),"Enable movie color conversion");mediaRequire(MFCreateSourceReaderFromURL(path.c_str(),attributes.value,out.put()),"Open supplied movie");mediaRequire(out->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE),"Select movie stream");const auto stream=video?MF_SOURCE_READER_FIRST_VIDEO_STREAM:MF_SOURCE_READER_FIRST_AUDIO_STREAM;mediaRequire(out->SetStreamSelection(stream,TRUE),"Enable movie stream");MediaPtr<IMFMediaType> type;mediaRequire(MFCreateMediaType(type.put()),"Create decoded movie format");mediaRequire(type->SetGUID(MF_MT_MAJOR_TYPE,video?MFMediaType_Video:MFMediaType_Audio),"Set movie media type");mediaRequire(type->SetGUID(MF_MT_SUBTYPE,video?MFVideoFormat_RGB32:MFAudioFormat_PCM),"Set decoded movie format");if(!video){MediaPtr<IMFMediaType> nativeAudio;mediaRequire(out->GetNativeMediaType(stream,0,nativeAudio.put()),"Read original movie audio format");mediaRequire(type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,MFGetAttributeUINT32(nativeAudio.value,MF_MT_AUDIO_NUM_CHANNELS,0)),"Set movie channels");mediaRequire(type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,MFGetAttributeUINT32(nativeAudio.value,MF_MT_AUDIO_SAMPLES_PER_SECOND,0)),"Set movie audio rate");mediaRequire(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16),"Set movie audio depth");}mediaRequire(out->SetCurrentMediaType(stream,nullptr,type.value),"Negotiate decoded movie stream");}
 explicit EnhancedMovie(const std::filesystem::path& path){openReader(path,reader,true);MediaPtr<IMFMediaType> type;mediaRequire(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,type.put()),"Read movie format");mediaRequire(MFGetAttributeSize(type.value,MF_MT_FRAME_SIZE,&width,&height),"Read movie dimensions");if(!width||width>4096||!height||height>2160)throw std::runtime_error("Unsupported enhanced movie dimensions");PROPVARIANT value{};mediaRequire(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE,MF_PD_DURATION,&value),"Read movie duration");if(value.vt==VT_UI8)duration=LONGLONG(value.uhVal.QuadPart);PropVariantClear(&value);if(duration<=0)throw std::runtime_error("Invalid movie duration");}
 bool next(){while(!ended){MediaPtr<IMFSample> sample;DWORD flags=0;mediaRequire(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,nullptr,&flags,&timestamp,sample.put()),"Decode movie frame");if(flags&MF_SOURCE_READERF_ERROR)throw std::runtime_error("Movie video stream failed");if(flags&MF_SOURCE_READERF_ENDOFSTREAM){ended=true;return false;}if(!sample.value)continue;MediaPtr<IMFMediaBuffer> buffer;mediaRequire(sample->ConvertToContiguousBuffer(buffer.put()),"Read decoded movie pixels");MediaPtr<IMF2DBuffer> twoD;pixels.resize(size_t(width)*height*4);if(SUCCEEDED(buffer->QueryInterface(IID_IMF2DBuffer,reinterpret_cast<void**>(twoD.put())))){BYTE* bytes=nullptr;LONG stride=0;mediaRequire(twoD->Lock2D(&bytes,&stride),"Lock movie pixels");for(uint32_t y=0;y<height;y++)std::memcpy(pixels.data()+size_t(y)*width*4,bytes+ptrdiff_t(y)*stride,size_t(width)*4);twoD->Unlock2D();}else{BYTE* bytes=nullptr;DWORD length=0;mediaRequire(buffer->Lock(&bytes,nullptr,&length),"Lock packed movie pixels");if(length<pixels.size()){buffer->Unlock();throw std::runtime_error("Truncated decoded movie frame");}std::memcpy(pixels.data(),bytes,pixels.size());buffer->Unlock();}return true;}return false;}
 std::vector<uint8_t> audio(const std::filesystem::path& path){MediaPtr<IMFSourceReader> sound;openReader(path,sound,false);MediaPtr<IMFMediaType> type;mediaRequire(sound->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,type.put()),"Read decoded PCM format");audioRate=MFGetAttributeUINT32(type.value,MF_MT_AUDIO_SAMPLES_PER_SECOND,0);audioChannels=MFGetAttributeUINT32(type.value,MF_MT_AUDIO_NUM_CHANNELS,0);if(audioRate<4000||audioRate>96000||audioChannels<1||audioChannels>2||MFGetAttributeUINT32(type.value,MF_MT_AUDIO_BITS_PER_SAMPLE,0)!=16)throw std::runtime_error("Unsupported decoded movie PCM format");std::vector<uint8_t> pcm;for(;;){MediaPtr<IMFSample> sample;DWORD flags=0;LONGLONG at=0;mediaRequire(sound->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM,0,nullptr,&flags,&at,sample.put()),"Decode movie audio");if(flags&MF_SOURCE_READERF_ERROR)throw std::runtime_error("Movie audio stream failed");if(sample.value){MediaPtr<IMFMediaBuffer> buffer;mediaRequire(sample->ConvertToContiguousBuffer(buffer.put()),"Read movie PCM");BYTE* bytes=nullptr;DWORD length=0;mediaRequire(buffer->Lock(&bytes,nullptr,&length),"Lock movie audio");if(length>64*1024*1024-pcm.size()){buffer->Unlock();throw std::runtime_error("Movie audio exceeds limit");}pcm.insert(pcm.end(),bytes,bytes+length);buffer->Unlock();}if(flags&MF_SOURCE_READERF_ENDOFSTREAM)break;}if(pcm.empty()||pcm.size()%(2*audioChannels))throw std::runtime_error("Missing or malformed movie audio");return pcm;}
};
#elif defined(TANKTICS_NO_FFMPEG_MOVIES)
// Bisection switch only: rebuild with this define to get the pre-port stub.
using LONGLONG=long long; // Media Foundation's 100-nanosecond clock type, defined by mfapi.h on Windows
struct EnhancedMovie {
 uint32_t width=0,height=0,audioRate=0,audioChannels=0;LONGLONG duration=0,timestamp=0;bool ended=true;
 std::vector<uint8_t> pixels;
 explicit EnhancedMovie(const std::filesystem::path&){throw std::runtime_error("Enhanced movie decoder unavailable on this platform");}
 bool next(){return false;}
 std::vector<uint8_t> audio(const std::filesystem::path&){return {};}
};
#else
using LONGLONG=long long; // Media Foundation's 100-nanosecond clock type, defined by mfapi.h on Windows
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#include <cstdlib>
#include <cmath>
#include <vector>

// POSIX media backend. One ffmpeg child process decodes the user's enhanced H264/AAC
// files through the rawvideo muxer with -pix_fmt bgra, whose memory order matches the
// XRGB8888 buffer the Windows Media Foundation path already feeds the renderer.
inline std::string findHelper(const std::string& name){
 if(name.find('/')!=std::string::npos)return name;
 const char* trail=std::getenv("PATH");const std::string places=trail&&*trail?trail:"/usr/local/bin:/usr/bin:/bin";
 for(size_t at=0;;){const auto cut=places.find(':',at);const auto dir=places.substr(at,cut==std::string::npos?std::string::npos:cut-at);
  if(!dir.empty()){const auto candidate=dir+"/"+name;if(access(candidate.c_str(),X_OK)==0)return candidate;}
  if(cut==std::string::npos)break;at=cut+1;}
 return {};
}
// execve takes one NULL-terminated argument vector; execvp's varargs cannot carry a vector built at runtime.
inline int spawnQuiet(const std::vector<std::string>& argv,int outFd){
 const auto program=findHelper(argv[0]);if(program.empty())throw std::runtime_error("Media helper program not found");
 std::vector<const char*> words;words.reserve(argv.size()+1);for(const auto& word:argv)words.push_back(word.c_str());words.push_back(nullptr);
 const auto pid=fork();if(pid<0)throw std::runtime_error("Could not start media helper");
 if(pid==0){dup2(outFd,1);const int sink=open("/dev/null",O_WRONLY);if(sink>=0)dup2(sink,2);execve(program.c_str(),const_cast<char**>(words.data()),nullptr);_exit(127);}
 return pid;
}
inline std::vector<std::string> splitOn(const std::string& text,char sep){std::vector<std::string> parts;size_t at=0;for(;;){const auto cut=text.find(sep,at);parts.push_back(text.substr(at,cut==std::string::npos?std::string::npos:cut-at));if(cut==std::string::npos)break;at=cut+1;}return parts;}
struct ChildPipe { // Helper child whose standard output is drained exactly once
 int fd=-1;pid_t pid=-1;
 void run(const std::vector<std::string>& argv){int descriptors[2];if(pipe(descriptors)<0)throw std::runtime_error("Could not open helper pipe");pid=spawnQuiet(argv,descriptors[1]);close(descriptors[1]);fd=descriptors[0];}
 std::string drain(){std::string out;char buffer[8192];ssize_t step;while((step=::read(fd,buffer,sizeof buffer))>0)out.append(buffer,buffer+step);close(fd);fd=-1;int status=0;do{status=waitpid(pid,&status,0);}while(status>=0);pid=-1;return out;}
 ~ChildPipe(){if(fd>=0)close(fd);if(pid>0){kill(pid,SIGKILL);int status=0;do{status=waitpid(pid,&status,0);}while(status>=0);}}
};
struct MovieReader { // Streaming video child kept alive across next() calls
 int fd=-1;pid_t pid=-1;
 void spawn(const std::filesystem::path& path){const auto p=path.string();int descriptors[2];if(pipe(descriptors)<0)throw std::runtime_error("Could not open movie pipe");pid=spawnQuiet({"ffmpeg","-loglevel","error","-i",p,"-f","rawvideo","-pix_fmt","bgra","-"},descriptors[1]);close(descriptors[1]);fd=descriptors[0];}
 int readAll(void* destination,int wanted)const{int got=0;while(got<wanted){const auto step=::read(fd,(char*)destination+got,wanted-got);if(step<=0)return got;got+=int(step);}return got;}
 ~MovieReader(){if(fd>=0)close(fd);if(pid>0){kill(pid,SIGKILL);int status=0;do{status=waitpid(pid,&status,0);}while(status>=0);}}
};
struct EnhancedMovie {
 uint32_t width=0,height=0,audioRate=0,audioChannels=0;LONGLONG duration=0,timestamp=0,period=0;uint64_t index=0;bool ended=false;
 std::vector<uint8_t> pixels;MovieReader reader;
 explicit EnhancedMovie(const std::filesystem::path& path){
  if(!std::filesystem::is_regular_file(path))throw std::runtime_error("Supplied movie is missing");
  const auto p=path.string();
  ChildPipe probe;probe.run({"ffprobe","-loglevel","error","-select_streams","v:0","-show_entries","stream=width,height,r_frame_rate,nb_frames:format=duration","-of","csv=p=0",p});
  auto probeText=probe.drain();for(auto& byte:probeText)if(byte=='\n')byte=',';
  auto fields=splitOn(probeText,',');
  while(fields.size()>1&&fields.back().empty())fields.pop_back();
  if(fields.size()<5)throw std::runtime_error("Invalid movie duration");
  width=uint32_t(std::stoul(fields[0]));height=uint32_t(std::stoul(fields[1]));
  const auto rate=splitOn(fields[2],'/');if(rate.size()==2)period=LONGLONG(1e7)*std::stoll(rate[1])/std::stoll(rate[0]);
  duration=LONGLONG(std::llround(std::strtod(fields[4].c_str(),nullptr)*1e7));
  if(duration<=0||period<=0||!width||width>4096||!height||height>2160)throw std::runtime_error("Unsupported enhanced movie dimensions");
  pixels.resize(size_t(width)*height*4);
  reader.spawn(path);
 }
 bool next(){if(ended)return false;
  if(reader.readAll(pixels.data(),int(pixels.size()))!=int(pixels.size())){ended=true;return false;}
  timestamp=LONGLONG(index)*period;++index;return true;}
 std::vector<uint8_t> audio(const std::filesystem::path& path){
  const auto p=path.string();
  ChildPipe probe;probe.run({"ffprobe","-loglevel","error","-select_streams","a:0","-show_entries","stream=sample_rate,channels","-of","csv=p=0",p});
  const auto fields=splitOn(probe.drain(),',');
  audioRate=fields.size()>0?uint32_t(std::stoul(fields[0])):0;audioChannels=fields.size()>1?uint32_t(std::stoul(fields[1])):0;
  if(audioRate<4000||audioRate>96000||audioChannels<1||audioChannels>2)throw std::runtime_error("Unsupported decoded movie PCM format");
  ChildPipe stream;stream.run({"ffmpeg","-loglevel","error","-i",p,"-vn","-f","s16le","-"});
  const auto raw=stream.drain();
  if(raw.empty()||raw.size()%(2*audioChannels))throw std::runtime_error("Missing or malformed movie audio");
  return std::vector<uint8_t>(raw.begin(),raw.end());}
};
#endif // platform movie decoder

//406840/4065a0 use ZERO-BASED CD table indices,40e570 stores track(i+1).
// Preserve physical disc numbering: logical1=track02, era game6=track07.
struct Soundtrack {
 SDL_AudioStream* stream=nullptr;bool initialized=false;std::filesystem::path folder;
 std::ifstream file;uint32_t dataStart=0,dataBytes=0,cursor=0;int track=-1,percent=75;bool half=false,firstMenu=true,visitedLevelMenu=false;
 float weatherAmbience=1;
 std::array<uint8_t,32768> block{};std::atomic<bool> nextMenu{false};
 Soundtrack()=default;Soundtrack(const Soundtrack&)=delete;Soundtrack& operator=(const Soundtrack&)=delete;~Soundtrack(){close();}
 static uint32_t word(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
 static int menuTrack(int era){return era>=0&&era<4?era+2:11;}
 static int gameTrack(int era,bool timeTrial){return timeTrial?10:era>=0&&era<4?era+6:1;}
 static std::string filename(int logical){if(logical<1||logical>11)throw std::runtime_error("Invalid original CD track index");const int physical=logical+1;return std::string("track")+(physical<10?"0":"")+std::to_string(physical)+".wav";}
 float desiredGain()const{int value=std::clamp(percent,0,100)*127/100;if(half)value>>=1;if(track==11&&value>5)value-=5;return value/127.0f*((half&&track>=6&&track<=9)?weatherAmbience:1.f);}
 bool setVolume(int value){percent=std::clamp(value,0,100);return !stream||SDL_SetAudioStreamGain(stream,desiredGain());}
 bool setWeatherAmbience(float value){value=std::clamp(value,0.f,1.f);if(value==weatherAmbience)return true;weatherAmbience=value;return !stream||SDL_SetAudioStreamGain(stream,desiredGain());}
 float gain()const{return stream?SDL_GetAudioStreamGain(stream):desiredGain();}
 void stop(){if(stream)SDL_DestroyAudioStream(stream);stream=nullptr;file.close();file.clear();track=-1;cursor=0;weatherAmbience=1;nextMenu=false;}
 void close(){stop();if(initialized)SDL_QuitSubSystem(SDL_INIT_AUDIO);initialized=false;}
 void open(const std::filesystem::path& path,int volume){folder=path;setVolume(volume);if(!initialized){if(!SDL_InitSubSystem(SDL_INIT_AUDIO))throw std::runtime_error(SDL_GetError());initialized=true;}}
 static void SDLCALL feed(void* owner,SDL_AudioStream* target,int additional,int){auto& music=*static_cast<Soundtrack*>(owner);while(additional>0){if(music.cursor==music.dataBytes){if(music.track==1){music.nextMenu=true;return;}music.file.clear();music.file.seekg(music.dataStart);music.cursor=0;}const auto count=std::min({uint32_t((additional+3)&~3),uint32_t(music.block.size()),music.dataBytes-music.cursor});if(!count||!music.file.read(reinterpret_cast<char*>(music.block.data()),count))return;if(!SDL_PutAudioStreamData(target,music.block.data(),int(count)))return;music.cursor+=count;additional-=int(count);}}
 void play(int logical,bool inGame=false){if(logical==track&&stream){half=inGame;setVolume(percent);return;}stop();file.open(folder/filename(logical),std::ios::binary);if(!file)throw std::runtime_error("Missing supplied soundtrack "+filename(logical));std::array<uint8_t,12> header{};if(!file.read(reinterpret_cast<char*>(header.data()),12)||std::memcmp(header.data(),"RIFF",4)||std::memcmp(header.data()+8,"WAVE",4))throw std::runtime_error("Invalid soundtrack WAV");bool format=false;dataBytes=0;for(int chunks=0;chunks<64&&!dataBytes;chunks++){std::array<uint8_t,8> chunk{};if(!file.read(reinterpret_cast<char*>(chunk.data()),8))break;const auto length=word(chunk.data()+4);const auto start=file.tellg();if(!std::memcmp(chunk.data(),"fmt ",4)){std::array<uint8_t,16> fmt{};if(length<16||!file.read(reinterpret_cast<char*>(fmt.data()),16)||fmt[0]!=1||fmt[1]||fmt[2]!=2||fmt[3]||word(fmt.data()+4)!=44100||fmt[14]!=16||fmt[15])throw std::runtime_error("Unsupported soundtrack PCM");format=true;}else if(!std::memcmp(chunk.data(),"data",4)){if(!format||!length||length%4)throw std::runtime_error("Invalid soundtrack data");dataStart=uint32_t(std::streamoff(start));dataBytes=length;break;}file.seekg(start+std::streamoff(length+(length&1)));}if(!dataBytes)throw std::runtime_error("Missing soundtrack PCM");file.seekg(0,std::ios::end);if(uint64_t(file.tellg())<uint64_t(dataStart)+dataBytes)throw std::runtime_error("Truncated soundtrack PCM");file.seekg(dataStart);track=logical;half=inGame;cursor=0;SDL_AudioSpec spec{SDL_AUDIO_S16LE,2,44100};stream=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&spec,feed,this);if(!stream||!setVolume(percent)||!SDL_ResumeAudioStreamDevice(stream))throw std::runtime_error(SDL_GetError());}
 void frontend(){play(firstMenu?1:11);firstMenu=false;}
 void eraMenu(int era){if(era>=0&&era<4)play(menuTrack(era));}
 void menuScreen(int screen){if((screen>=3&&screen<=6)||screen==24){visitedLevelMenu=true;if(screen>=3&&screen<=6)eraMenu(screen-3);}else if((screen==1||screen==0)&&visitedLevelMenu){frontend();visitedLevelMenu=false;}}
 void gameplay(int era,bool trial=false){play(gameTrack(era,trial),!trial);}
 void pump(){if(nextMenu.exchange(false))play(11,half);}
 void outcome(){stop();}
};
