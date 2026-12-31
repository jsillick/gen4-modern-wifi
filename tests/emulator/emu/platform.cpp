// SPDX-License-Identifier: GPL-3.0-or-later
// melonDS's Platform interface without a window, sound or a real network. Nothing is ever written to a file here.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include "Platform.h"
#include "instance.h"
namespace melonDS::Platform
{
static FILE* F(FileHandle *f) { return (FILE*)f; }
static Instance* I(void *u) { return (Instance*)u; }
void SignalStop(StopReason r, void *u) { fprintf(stderr, "[emu %d] stopped, reason %d\n", I(u) ? I(u)->id : -1, r); if(I(u)) I(u)->stopped = true; }
std::string GetLocalFilePath(const std::string &n) { return n; }
FileHandle* OpenFile(const std::string &p, FileMode m) { if(m & Write) return nullptr; return (FileHandle*)fopen(p.c_str(), "rb"); } // Nothing gets written by the emulator.
FileHandle* OpenLocalFile(const std::string &p, FileMode m) { return OpenFile(p, m); }
bool FileExists(const std::string &n) { return access(n.c_str(), R_OK) == 0; }
bool LocalFileExists(const std::string &n) { return FileExists(n); }
bool CheckFileWritable(const std::string&) { return false; }
bool CheckLocalFileWritable(const std::string&) { return false; }
bool CloseFile(FileHandle *f) { return fclose(F(f)) == 0; }
bool IsEndOfFile(FileHandle *f) { return feof(F(f)); }
bool FileReadLine(char *s, int n, FileHandle *f) { return fgets(s, n, F(f)) != nullptr; }
u64 FilePosition(FileHandle *f) { return ftell(F(f)); }
bool FileSeek(FileHandle *f, s64 o, FileSeekOrigin w) { return fseek(F(f), o, w == FileSeekOrigin::Start ? SEEK_SET : w == FileSeekOrigin::Current ? SEEK_CUR : SEEK_END) == 0; }
void FileRewind(FileHandle *f) { rewind(F(f)); }
u64 FileRead(void *d, u64 s, u64 n, FileHandle *f) { return fread(d, s, n, F(f)); }
bool FileFlush(FileHandle *f) { return fflush(F(f)) == 0; }
u64 FileWrite(const void *d, u64 s, u64 n, FileHandle *f) { return fwrite(d, s, n, F(f)); }
u64 FileWriteFormatted(FileHandle *f, const char *fmt, ...) { va_list a; va_start(a, fmt); int r = vfprintf(F(f), fmt, a); va_end(a); return r; }
u64 FileLength(FileHandle *f) { long p = ftell(F(f)); fseek(F(f), 0, SEEK_END); long e = ftell(F(f)); fseek(F(f), p, SEEK_SET); return e; }
int logLevel = Warn;
void Log(LogLevel l, const char *fmt, ...) { if((int)l < logLevel) return; va_list a; va_start(a, fmt); fprintf(stderr, "[melonDS] "); vfprintf(stderr, fmt, a); va_end(a); }
Thread* Thread_Create(std::function<void()> f) { return (Thread*)new std::thread(std::move(f)); }
void Thread_Free(Thread *t) { auto *x = (std::thread*)t; if(x->joinable()) x->join(); delete x; }
void Thread_Wait(Thread *t) { auto *x = (std::thread*)t; if(x->joinable()) x->join(); }
struct Sema { std::mutex m; std::condition_variable c; int n = 0; };
Semaphore* Semaphore_Create() { return (Semaphore*)new Sema; }
void Semaphore_Free(Semaphore *s) { delete (Sema*)s; }
void Semaphore_Reset(Semaphore *s) { auto *x = (Sema*)s; std::lock_guard<std::mutex> l(x->m); x->n = 0; }
void Semaphore_Wait(Semaphore *s) { auto *x = (Sema*)s; std::unique_lock<std::mutex> l(x->m); x->c.wait(l, [&]{ return x->n > 0; }); x->n--; }
bool Semaphore_TryWait(Semaphore *s, int ms)
{
	auto *x = (Sema*)s; std::unique_lock<std::mutex> l(x->m); const auto free = [&]{ return x->n > 0; };
	if(ms == 0 ? !free() : !x->c.wait_for(l, std::chrono::milliseconds(ms), free)) return false; // Waiting for 0 ms takes 60 us.
	x->n--; return true;
}
void Semaphore_Post(Semaphore *s, int c) { auto *x = (Sema*)s; { std::lock_guard<std::mutex> l(x->m); x->n += c; } x->c.notify_all(); }
Mutex* Mutex_Create() { return (Mutex*)new std::mutex; }
void Mutex_Free(Mutex *m) { delete (std::mutex*)m; }
void Mutex_Lock(Mutex *m) { ((std::mutex*)m)->lock(); }
void Mutex_Unlock(Mutex *m) { ((std::mutex*)m)->unlock(); }
bool Mutex_TryLock(Mutex *m) { return ((std::mutex*)m)->try_lock(); }
void Sleep(u64 us) { usleep(us); }
u64 GetUSCount() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
u64 GetMSCount() { return GetUSCount() / 1000; }
void WriteNDSSave(const u8*, u32, u32, u32 n, void *u) { I(u)->saveWrites++; I(u)->savedBytes += n; } // Stays in memory.
void WriteGBASave(const u8*, u32, u32, u32, void*) {}
void WriteFirmware(const Firmware&, u32, u32, void*) {}
void WriteDateTime(int, int, int, int, int, int, void*) {}
static LocalMP& mp() { static LocalMP m; return m; }
static int count(void *u, int kind, int r) { if(r > 0) I(u)->mp[kind]++; return r; }
void MP_Begin(void *u) { mp().Begin(I(u)->id); }
void MP_End(void *u) { mp().End(I(u)->id); }
int MP_SendPacket(u8 *d, int n, u64 t, void *u) { I(u)->sawFrame(d, n, true); return count(u, 0, mp().SendPacket(I(u)->id, d, n, t)); }
int MP_RecvPacket(u8 *d, u64 *t, void *u) { int r = mp().RecvPacket(I(u)->id, d, t); if(r > 0) I(u)->sawFrame(d, r, false); return count(u, 1, r); }
int MP_SendCmd(u8 *d, int n, u64 t, void *u) { return count(u, 2, mp().SendCmd(I(u)->id, d, n, t)); }
int MP_SendReply(u8 *d, int n, u64 t, u16 a, void *u) { return count(u, 3, mp().SendReply(I(u)->id, d, n, t, a)); }
int MP_SendAck(u8 *d, int n, u64 t, void *u) { return count(u, 4, mp().SendAck(I(u)->id, d, n, t)); }
// With shorter limits replies get lost when all cores are busy.
static void waitFor(void *u) { mp().SetRecvTimeout(Instance::parked[!I(u)->id] ? 0 : 25); }
int MP_RecvHostPacket(u8 *d, u64 *t, void *u) { waitFor(u); return count(u, 5, mp().RecvHostPacket(I(u)->id, d, t)); }
u16 MP_RecvReplies(u8 *d, u64 t, u16 m, void *u) { waitFor(u); return mp().RecvReplies(I(u)->id, d, t, m); }
int Net_SendPacket(u8*, int n, void *u) { I(u)->stockNetSent++; return n; } // Not connected to anything.
int Net_RecvPacket(u8*, void*) { return 0; }
void Camera_Start(int, void*) {} void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}
void Mic_Start(void*) {} void Mic_Stop(void*) {} int Mic_ReadInput(s16*, int, void*) { return 0; }
AACDecoder* AAC_Init() { return nullptr; } void AAC_DeInit(AACDecoder*) {} bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }
bool Addon_KeyDown(KeyType, void*) { return false; } void Addon_RumbleStart(u32, void*) {} void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0; }
DynamicLibrary* DynamicLibrary_Load(const char*) { return nullptr; } void DynamicLibrary_Unload(DynamicLibrary*) {}
void* DynamicLibrary_LoadFunction(DynamicLibrary*, const char*) { return nullptr; }
}
