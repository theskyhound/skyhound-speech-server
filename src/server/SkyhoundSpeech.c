/* SkyhoundSpeech.c - the Skyhound Speech Server (64-bit), Kokoro voices. Was kokoro_server.c (Claude-050).
 *
 * Uses the full Kokoro model and waits for text on the named pipe
 * \\.\pipe\SkyhoundSpeech and makes the speech one sentence at a time.
 * Apps such as SkyTools ask for the sound (AUDIO) and play it themselves.
 *
 * Usage: SkyhoundSpeech [threads] [play] [service] [idle<minutes>]
 *   threads: default the number of logical processors, at most 6
 *   play: also accept SPEAK (the server plays the sound itself). Claude-063
 *   service: run as a Windows service (Claude-066). The installer sets it up; by hand, as administrator:
 *     sc create SkyhoundSpeech binPath= "<folder>\SkyhoundSpeech.exe service" start= auto DisplayName= "Skyhound Speech Server"
 *     sc start SkyhoundSpeech        (sc stop / sc delete SkyhoundSpeech to stop / remove)
 *   idle<minutes>: for this run only, unload after that many minutes without speech instead of
 *     the saved setting (idle alone: 120; idle0: never). For testing.
 *   The pipe lets signed-in users read and write, and refuses other computers.
 *
 * Claude-070 startup: the pipe opens at once and the model loads in the background, then makes one
 * silent sentence (the first sentence after a Windows start is slow: measured 2 s instead of 0.6 s
 * on a fast PC, 4.4 s instead of 1.6 s on a slow laptop). Speech asked for meanwhile waits for it;
 * STATUS tells when it is done.
 * Idle unload: the model unloads after the idle time without speech (default 2 hours), saving about
 * 620 MB; the first speech after that waits for the model to load again (measured 1.4 s on a fast PC,
 * 3 s on a slow laptop; the log gives the time). With "never" (0) it stays loaded. The IDLE request
 * changes the time; it is saved in SkyhoundSpeech.ini next to the exe ([Server] IdleMinutes), so it
 * lasts and every app shares it.
 *
 * Runs without a window (built as a Windows program). Its log goes to SkyhoundSpeech.log
 * next to the exe, started fresh each run (Claude-071 speech by voice, speed and length only, not the text). Stop it with "kokoro_say quit" (not as a service).
 * The model folder kokoro-multi-lang-v1_0 sits next to the exe.
 *
 * Pipe protocol (message mode, one request per message; replies are messages):
 *   AUDIO <voice_id> <speed> <text>   Claude-063 the sound comes back to the app:
 *                                     "FORMAT <rate> 16 1" (samples per second, bits, channels),
 *                                     then one message per sentence as soon as it is made:
 *                                     "PCM\n" followed by 16-bit little-endian samples,
 *                                     then DONE, STOPPED or ERROR <reason>
 *   SPEAK <voice_id> <speed> <text>   only when started with "play": the server plays it;
 *                                     reply when speech ends: DONE, STOPPED or ERROR <reason>
 *   STOP                              stops the current speech; reply OK
 *   PING                              reply READY
 *   STATUS                            Claude-070 the startup load: reply "STATUS LOADING" (speech
 *                                     waits for it), "STATUS READY" (stays so after an idle unload)
 *                                     or "STATUS ERROR <reason>"
 *   IDLE [<minutes>]                  with minutes (0 = never, up to 1440): sets and saves the idle
 *                                     unload time; reply "IDLE <minutes>", or ERROR when it can't be
 *                                     saved (nothing changes then). Alone: reply "IDLE <minutes>"
 *   VERSION                           Claude-063 reply "VERSION 1" and the requests accepted
 *   VOICES                            Claude-063 reply: one "<voice_id> <name>" line per voice
 *   QUIT                              reply OK, then the program exits
 * Text arrives in the Windows code page and is
 * converted to UTF-8 for the model. Speech requests take turns.
 */

#include <windows.h>
#include <mmsystem.h>
#include <sddl.h>	/* Claude-066 pipe permissions */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "sherpa-onnx/c-api/c-api.h"

#define MODEL_FOLDER "kokoro-multi-lang-v1_0"   /* Claude-051 next to the exe */
#define PIPE_NAME "\\\\.\\pipe\\SkyhoundSpeech"
#define SERVER_VERSION "1.0.0"   /* also in SkyhoundSpeech.rc */
#define PIPE_BUFFER 65536

static const SherpaOnnxOfflineTts *tts = NULL;
static int sample_rate = 24000;

static CRITICAL_SECTION speak_lock;    /* one speech at a time */
static CRITICAL_SECTION wave_lock;     /* guards wave_out for STOP */
static HWAVEOUT wave_out = NULL;
static volatile LONG stop_requested = 0;
static volatile LONG quit_requested = 0;
static int play_mode = 0;              /* Claude-063 "play": SPEAK accepted */
#define THREADS_MAX 6
static int threads = 0;                /* Claude-066 moved out of main(); 0: the logical processors, at most THREADS_MAX */
#define IDLE_DEFAULT 120               /* minutes; Claude-070 was 30 */
#define IDLE_MAX 1440
static volatile int idle_minutes = IDLE_DEFAULT;   /* unload the model after this many minutes without speech (0: never) */
static int idle_override = -1;         /* "idle<minutes>" on the command line: this run only */
static volatile DWORD last_speech = 0; /* GetTickCount() of the last speech request */
static volatile LONG startup_state = 0;   /* Claude-070 the startup load: 0 loading, 1 done, 2 failed */
static SherpaOnnxOfflineTtsConfig tts_config;
static char model_path[MAX_PATH], voices_path[MAX_PATH], tokens_path[MAX_PATH], data_dir_path[MAX_PATH], lexicon_path[MAX_PATH];

/* Claude-066 Windows service */
#define SERVICE_NAME "SkyhoundSpeech"
#ifndef PIPE_REJECT_REMOTE_CLIENTS
#define PIPE_REJECT_REMOTE_CLIENTS 0x00000008
#endif
static int service_mode = 0;
static SERVICE_STATUS_HANDLE service_handle = NULL;
static SERVICE_STATUS service_status;
static FILE *log_file = NULL;
static CRITICAL_SECTION log_lock;

typedef struct BLOCK {
   WAVEHDR hdr;
   short *data;
   struct BLOCK *next;
} BLOCK;

typedef struct {
   BLOCK *first;
   BLOCK *last;
   int failed;
} PLAYBACK;

static void Log(const char *format, ...)
{
   SYSTEMTIME st;
   va_list args;

   if(!log_file) return;
   EnterCriticalSection(&log_lock);
   GetLocalTime(&st);
   fprintf(log_file, "%04d-%02d-%02d %02d:%02d:%02d ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
   va_start(args, format);
   vfprintf(log_file, format, args);
   va_end(args);
   fprintf(log_file, "\n");
   fflush(log_file);
   LeaveCriticalSection(&log_lock);
}

/* Builds the path of a file next to the exe. */
static void ExeFolderPath(char *path, const char *name)
{
   char *p;

   GetModuleFileNameA(NULL, path, MAX_PATH);
   p = strrchr(path, '\\');
   if(p) strcpy(p + 1, name);
   else strcpy(path, name);
}

/* Loads the model when it isn't loaded (call holding speak_lock); 0 when it fails. */
static int ModelLoad(void)
{
   DWORD start;

   if(tts) return 1;

   start = GetTickCount();
   Log("Loading %s (%d threads)", tts_config.model.kokoro.model, threads);
   tts = SherpaOnnxCreateOfflineTts(&tts_config);
   if(!tts) {
      Log("Model failed to load");
      return 0;
   }
   sample_rate = SherpaOnnxOfflineTtsSampleRate(tts);
   Log("Model loaded in %lu ms", GetTickCount() - start);
   return 1;
}

/* Claude-070 loads the model at startup, then makes one silent sentence so that no app waits for the
   slow first sentence. Speech requests wait on speak_lock meanwhile. */
static DWORD WINAPI StartupThread(LPVOID param)
{
   SherpaOnnxGenerationConfig g;
   const SherpaOnnxGeneratedAudio *a;
   DWORD start;

   (void)param;
   EnterCriticalSection(&speak_lock);
   if(!ModelLoad()) {
      LeaveCriticalSection(&speak_lock);
      InterlockedExchange(&startup_state, 2);
      return 0;
   }
   start = GetTickCount();
   memset(&g, 0, sizeof(g));
   g.sid = 0;
   g.speed = 1.0f;
   g.silence_scale = 0.2f;
   a = SherpaOnnxOfflineTtsGenerateWithConfig(tts, "The voices are ready.", &g, NULL, NULL);
   if(a) SherpaOnnxDestroyOfflineTtsGeneratedAudio(a);
   Log("Warm-up sentence made in %lu ms", GetTickCount() - start);
   last_speech = GetTickCount();   /* the idle time counts from now */
   LeaveCriticalSection(&speak_lock);
   InterlockedExchange(&startup_state, 1);
   return 0;
}

/* Unloads the model after idle_minutes without speech (not when 0); checks every 15 seconds. */
static DWORD WINAPI IdleThread(LPVOID param)
{
   int minutes;

   (void)param;
   while(!quit_requested) {
      Sleep(15000);
      minutes = idle_minutes;
      if(minutes > 0 && tts && GetTickCount() - last_speech > (DWORD)minutes * 60000 && TryEnterCriticalSection(&speak_lock)) {
         if(tts) {
            SherpaOnnxDestroyOfflineTts(tts);
            tts = NULL;
            Log("Model unloaded after %d minute%s without speech", minutes, minutes == 1 ? "" : "s");
         }
         LeaveCriticalSection(&speak_lock);
      }
   }
   return 0;
}

/* Text for the log: "never" or "30 minutes" */
static const char *IdleText(int minutes)
{
   static char text[32];

   if(minutes <= 0) return "never";
   sprintf(text, "%d minute%s", minutes, minutes == 1 ? "" : "s");
   return text;
}

/* The idle time saved in SkyhoundSpeech.ini; IDLE_DEFAULT when there is none. */
static int IdleLoad(void)
{
   char path[MAX_PATH];
   int minutes;

   ExeFolderPath(path, "SkyhoundSpeech.ini");
   minutes = GetPrivateProfileIntA("Server", "IdleMinutes", IDLE_DEFAULT, path);
   if(minutes < 0 || minutes > IDLE_MAX) minutes = IDLE_DEFAULT;
   return minutes;
}

/* IDLE <minutes>: saves and applies a new idle time; 0 when it can't be saved. */
static int IdleSet(int minutes)
{
   char path[MAX_PATH], value[16];

   ExeFolderPath(path, "SkyhoundSpeech.ini");
   sprintf(value, "%d", minutes);
   if(!WritePrivateProfileStringA("Server", "IdleMinutes", value, path)) {
      Log("Could not save the idle time in %s (%lu)", path, GetLastError());
      return 0;
   }
   last_speech = GetTickCount();   /* the new time counts from now */
   idle_minutes = minutes;
   Log("Idle unload set to %s", IdleText(minutes));
   return 1;
}

/* Opens SkyhoundSpeech.log next to the exe, replacing the last run's log. */
static void OpenLog(void)
{
   char path[MAX_PATH];

   ExeFolderPath(path, "SkyhoundSpeech.log");
   log_file = fopen(path, "w");
}

/* Called by sherpa-onnx with each generated sentence: queue it for playback. */
static int32_t SentenceReady(const float *samples, int32_t n, float progress, void *arg)
{
   PLAYBACK *pb = (PLAYBACK *)arg;
   BLOCK *b;
   int32_t i;
   float s;

   (void)progress;
   if(stop_requested) return 0;
   if(n <= 0 || !wave_out) return 1;

   b = (BLOCK *)calloc(1, sizeof(BLOCK));
   if(!b) { pb->failed = 1; return 0; }
   b->data = (short *)malloc(n * sizeof(short));
   if(!b->data) { free(b); pb->failed = 1; return 0; }

   for(i=0; i<n; i++) {
      s = samples[i];
      if(s > 1.0f) s = 1.0f;
      if(s < -1.0f) s = -1.0f;
      b->data[i] = (short)(s * 32767.0f);
   }

   b->hdr.lpData = (LPSTR)b->data;
   b->hdr.dwBufferLength = n * sizeof(short);

   EnterCriticalSection(&wave_lock);
   waveOutPrepareHeader(wave_out, &b->hdr, sizeof(WAVEHDR));
   waveOutWrite(wave_out, &b->hdr, sizeof(WAVEHDR));
   LeaveCriticalSection(&wave_lock);

   if(pb->last) pb->last->next = b;
   else pb->first = b;
   pb->last = b;

   return stop_requested ? 0 : 1;
}

/* Converts Windows code page text to UTF-8. Caller frees. */
static char *ToUTF8(const char *text)
{
   int wlen, ulen;
   wchar_t *w;
   char *u;

   wlen = MultiByteToWideChar(CP_ACP, 0, text, -1, NULL, 0);
   if(wlen <= 0) return NULL;
   w = (wchar_t *)malloc(wlen * sizeof(wchar_t));
   if(!w) return NULL;
   MultiByteToWideChar(CP_ACP, 0, text, -1, w, wlen);
   ulen = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
   u = (ulen > 0) ? (char *)malloc(ulen) : NULL;
   if(u) WideCharToMultiByte(CP_UTF8, 0, w, -1, u, ulen, NULL, NULL);
   free(w);
   return u;
}

/* Speaks text; returns the reply for the client. */
static const char *Speak(int sid, float speed, const char *text)
{
   SherpaOnnxGenerationConfig g;
   const SherpaOnnxGeneratedAudio *a;
   WAVEFORMATEX wf;
   PLAYBACK pb;
   BLOCK *b, *next;
   char *utf8;
   const char *reply = "DONE";
   int done;

   utf8 = ToUTF8(text);
   if(!utf8) return "ERROR text conversion";

   EnterCriticalSection(&speak_lock);
   InterlockedExchange(&stop_requested, 0);
   last_speech = GetTickCount();
   if(!ModelLoad()) {
      LeaveCriticalSection(&speak_lock);
      free(utf8);
      return "ERROR model";
   }

   memset(&wf, 0, sizeof(wf));
   wf.wFormatTag = WAVE_FORMAT_PCM;
   wf.nChannels = 1;
   wf.nSamplesPerSec = sample_rate;
   wf.wBitsPerSample = 16;
   wf.nBlockAlign = 2;
   wf.nAvgBytesPerSec = sample_rate * 2;

   EnterCriticalSection(&wave_lock);
   if(waveOutOpen(&wave_out, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) wave_out = NULL;
   LeaveCriticalSection(&wave_lock);
   if(!wave_out) {
      LeaveCriticalSection(&speak_lock);
      free(utf8);
      return "ERROR audio device";
   }

   memset(&g, 0, sizeof(g));
   g.sid = sid;
   g.speed = (speed > 0.1f) ? speed : 1.0f;
   g.silence_scale = 0.2f;

   memset(&pb, 0, sizeof(pb));
   a = SherpaOnnxOfflineTtsGenerateWithConfig(tts, utf8, &g, SentenceReady, &pb);
   if(a) SherpaOnnxDestroyOfflineTtsGeneratedAudio(a);
   else if(!stop_requested) reply = "ERROR generation";
   if(pb.failed) reply = "ERROR out of memory";

   /* wait for the queued sentences to finish (or STOP to reset them) */
   do {
      done = 1;
      for(b=pb.first; b; b=b->next) {
         if(!(b->hdr.dwFlags & WHDR_DONE)) { done = 0; break; }
      }
      if(!done) Sleep(20);
   } while(!done);

   EnterCriticalSection(&wave_lock);
   for(b=pb.first; b; b=next) {
      next = b->next;
      waveOutUnprepareHeader(wave_out, &b->hdr, sizeof(WAVEHDR));
      free(b->data);
      free(b);
   }
   waveOutClose(wave_out);
   wave_out = NULL;
   LeaveCriticalSection(&wave_lock);

   if(stop_requested) reply = "STOPPED";
   LeaveCriticalSection(&speak_lock);
   free(utf8);
   return reply;
}

/* Claude-063 voice names in voice-number order (the model's speaker_names) */
static const char *voice_names[] = {
   "af_alloy", "af_aoede", "af_bella", "af_heart", "af_jessica", "af_kore", "af_nicole", "af_nova",
   "af_river", "af_sarah", "af_sky", "am_adam", "am_echo", "am_eric", "am_fenrir", "am_liam",
   "am_michael", "am_onyx", "am_puck", "am_santa", "bf_alice", "bf_emma", "bf_isabella", "bf_lily",
   "bm_daniel", "bm_fable", "bm_george", "bm_lewis", "ef_dora", "em_alex", "ff_siwis", "hf_alpha",
   "hf_beta", "hm_omega", "hm_psi", "if_sara", "im_nicola", "jf_alpha", "jf_gongitsune", "jf_nezumi",
   "jf_tebukuro", "jm_kumo", "pf_dora", "pm_alex", "pm_santa", "zf_xiaobei", "zf_xiaoni", "zf_xiaoxiao",
   "zf_xiaoyi", "zm_yunjian", "zm_yunxi", "zm_yunxia", "zm_yunyang", "em_santa"
};
#define VOICE_NAME_COUNT ((int) (sizeof(voice_names) / sizeof(voice_names[0])))

typedef struct {
   HANDLE pipe;
   int failed;
} SENDING;

/* Claude-063 called by sherpa-onnx with each generated sentence: send it to the app. */
static int32_t SentenceToApp(const float *samples, int32_t n, float progress, void *arg)
{
   SENDING *snd = (SENDING *)arg;
   char *msg;
   short *out;
   DWORD written;
   int32_t i;
   float s;

   (void)progress;
   if(stop_requested) return 0;
   if(n <= 0) return 1;

   msg = (char *)malloc(4 + n * sizeof(short));
   if(!msg) { snd->failed = 1; return 0; }
   memcpy(msg, "PCM\n", 4);
   out = (short *)(msg + 4);
   for(i=0; i<n; i++) {
      s = samples[i];
      if(s > 1.0f) s = 1.0f;
      if(s < -1.0f) s = -1.0f;
      out[i] = (short)(s * 32767.0f);
   }

   if(!WriteFile(snd->pipe, msg, 4 + n * sizeof(short), &written, NULL)) snd->failed = 1;   /* app gone */
   free(msg);

   return (stop_requested || snd->failed) ? 0 : 1;
}

/* Claude-063 makes the speech and sends it to the app; returns the final reply. */
static const char *Audio(HANDLE pipe, int sid, float speed, const char *text)
{
   SherpaOnnxGenerationConfig g;
   const SherpaOnnxGeneratedAudio *a;
   SENDING snd;
   char format[64];
   char *utf8;
   const char *reply = "DONE";
   DWORD written;

   utf8 = ToUTF8(text);
   if(!utf8) return "ERROR text conversion";

   EnterCriticalSection(&speak_lock);
   InterlockedExchange(&stop_requested, 0);
   last_speech = GetTickCount();
   if(!ModelLoad()) {
      LeaveCriticalSection(&speak_lock);
      free(utf8);
      return "ERROR model";
   }

   sprintf(format, "FORMAT %d 16 1", sample_rate);
   WriteFile(pipe, format, (DWORD)strlen(format), &written, NULL);

   memset(&g, 0, sizeof(g));
   g.sid = sid;
   g.speed = (speed > 0.1f) ? speed : 1.0f;
   g.silence_scale = 0.2f;

   memset(&snd, 0, sizeof(snd));
   snd.pipe = pipe;
   a = SherpaOnnxOfflineTtsGenerateWithConfig(tts, utf8, &g, SentenceToApp, &snd);
   if(a) SherpaOnnxDestroyOfflineTtsGeneratedAudio(a);
   else if(!stop_requested && !snd.failed) reply = "ERROR generation";
   if(snd.failed) reply = "ERROR sending";
   last_speech = GetTickCount();
   if(stop_requested) reply = "STOPPED";

   LeaveCriticalSection(&speak_lock);
   free(utf8);
   return reply;
}

static void Stop(void)
{
   InterlockedExchange(&stop_requested, 1);
   EnterCriticalSection(&wave_lock);
   if(wave_out) waveOutReset(wave_out);
   LeaveCriticalSection(&wave_lock);
}

/* Reads one whole pipe message. Caller frees. */
static char *ReadMessage(HANDLE pipe)
{
   char *buf = NULL, *grown;
   DWORD size = 0, got;
   BOOL ok;

   for(;;) {
      grown = (char *)realloc(buf, size + PIPE_BUFFER + 1);
      if(!grown) { free(buf); return NULL; }
      buf = grown;
      ok = ReadFile(pipe, buf + size, PIPE_BUFFER, &got, NULL);
      size += got;
      if(ok) break;
      if(GetLastError() != ERROR_MORE_DATA) { free(buf); return NULL; }
   }
   buf[size] = 0;
   return buf;
}

static DWORD WINAPI ClientThread(LPVOID param)
{
   HANDLE pipe = (HANDLE)param;
   char *msg;
   const char *reply;
   DWORD written;
   int sid, used;
   float speed;
   char version[128];
   char *list = NULL;   /* Claude-063 VOICES reply */
   int i;

   while((msg = ReadMessage(pipe)) != NULL) {
      if(strncmp(msg, "AUDIO ", 6) == 0) {	/* Claude-063 */
         used = 0;
         if(sscanf(msg + 6, "%d %f %n", &sid, &speed, &used) >= 2 && used > 0) {
            Log("Audio (voice %d, speed %.2f, %d characters)", sid, speed, (int)strlen(msg + 6 + used));	/* Claude-071 not the text: the log is readable by every user */
            reply = Audio(pipe, sid, speed, msg + 6 + used);
            Log("  %s", reply);
         }
         else reply = "ERROR bad AUDIO";
      }
      else if(strncmp(msg, "SPEAK ", 6) == 0 && !play_mode) reply = "ERROR SPEAK is off (start the server with play)";	/* Claude-063 */
      else if(strncmp(msg, "SPEAK ", 6) == 0) {
         used = 0;
         if(sscanf(msg + 6, "%d %f %n", &sid, &speed, &used) >= 2 && used > 0) {
            Log("Speak (voice %d, speed %.2f, %d characters)", sid, speed, (int)strlen(msg + 6 + used));	/* Claude-071 not the text */
            reply = Speak(sid, speed, msg + 6 + used);
            Log("  %s", reply);
         }
         else reply = "ERROR bad SPEAK";
      }
      else if(strcmp(msg, "STOP") == 0) {
         Log("Stop");
         Stop();
         reply = "OK";
      }
      else if(strcmp(msg, "PING") == 0) reply = "READY";
      else if(strcmp(msg, "STATUS") == 0) {	/* Claude-070 */
         if(startup_state == 0) reply = "STATUS LOADING";
         else if(startup_state == 1) reply = "STATUS READY";
         else reply = "STATUS ERROR the model did not load";
      }
      else if(strcmp(msg, "IDLE") == 0) {
         sprintf(version, "IDLE %d", idle_minutes);
         reply = version;
      }
      else if(strncmp(msg, "IDLE ", 5) == 0) {
         used = atoi(msg + 5);
         if(used < 0 || used > IDLE_MAX || msg[5] < '0' || msg[5] > '9') reply = "ERROR bad IDLE";
         else if(!IdleSet(used)) reply = "ERROR could not save the idle time";
         else {
            sprintf(version, "IDLE %d", idle_minutes);
            reply = version;
         }
      }
      else if(strcmp(msg, "VERSION") == 0) {	/* Claude-063 */
         sprintf(version, "VERSION 1 AUDIO STOP PING STATUS IDLE VERSION VOICES QUIT%s SERVER " SERVER_VERSION, play_mode ? " SPEAK" : "");
         reply = version;
      }
      else if(strcmp(msg, "VOICES") == 0) {	/* Claude-063 */
         list = (char *)malloc(VOICE_NAME_COUNT * 24);
         if(list) {
            list[0] = 0;
            for(i=0; i<VOICE_NAME_COUNT; i++) sprintf(list + strlen(list), "%d %s\n", i, voice_names[i]);
            reply = list;
         }
         else reply = "ERROR out of memory";
      }
      else if(strcmp(msg, "QUIT") == 0 && service_mode) reply = "ERROR running as a service (sc stop " SERVICE_NAME ")";	/* Claude-066 */
      else if(strcmp(msg, "QUIT") == 0) {
         Log("Quit");
         InterlockedExchange(&quit_requested, 1);
         Stop();
         reply = "OK";
      }
      else reply = "ERROR unknown request";

      free(msg);
      WriteFile(pipe, reply, (DWORD)strlen(reply), &written, NULL);
      FlushFileBuffers(pipe);
      if(list) { free(list); list = NULL; }	/* Claude-063 */

      if(quit_requested) {
         DisconnectNamedPipe(pipe);
         CloseHandle(pipe);
         ExitProcess(0);
      }
   }

   DisconnectNamedPipe(pipe);
   CloseHandle(pipe);
   return 0;
}

/* Claude-066 the server: start loading the model (Claude-070 in the background), then serve the pipe until
   QUIT or a service stop. Was main(). */
static int RunServer(void)
{
   HANDLE pipe, thread, mutex;
   SECURITY_ATTRIBUTES sa;
   PSECURITY_DESCRIPTOR sd = NULL;
   char dir[MAX_PATH];

   /* only one copy runs, also across the service and a signed-in user (Claude-066 Global) */
   mutex = CreateMutexA(NULL, FALSE, "Global\\SkyhoundSpeechServer");
   if(!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
      return 0;   /* already running (or the service's copy, which a user may not open); leave its log alone */
   }

   InitializeCriticalSection(&speak_lock);
   InitializeCriticalSection(&wave_lock);
   InitializeCriticalSection(&log_lock);
   OpenLog();

   ExeFolderPath(dir, MODEL_FOLDER);
   sprintf(model_path, "%s\\model.onnx", dir);
   sprintf(voices_path, "%s\\voices.bin", dir);
   sprintf(tokens_path, "%s\\tokens.txt", dir);
   sprintf(data_dir_path, "%s\\espeak-ng-data", dir);
   sprintf(lexicon_path, "%s\\lexicon-us-en.txt", dir);

   memset(&tts_config, 0, sizeof(tts_config));
   tts_config.model.kokoro.model    = model_path;
   tts_config.model.kokoro.voices   = voices_path;
   tts_config.model.kokoro.tokens   = tokens_path;
   tts_config.model.kokoro.data_dir = data_dir_path;
   tts_config.model.kokoro.lexicon  = lexicon_path;
   tts_config.model.kokoro.length_scale = 1.0f;
   tts_config.model.num_threads = threads;
   tts_config.model.provider = "cpu";
   tts_config.max_num_sentences = 1;

   Log("Skyhound Speech Server " SERVER_VERSION);
   idle_minutes = (idle_override >= 0) ? idle_override : IdleLoad();
   Log("Idle unload: %s%s", IdleText(idle_minutes), (idle_override >= 0) ? " (command line, this run only)" : "");
   if(GetFileAttributesA(model_path) == INVALID_FILE_ATTRIBUTES) {
      Log("Model not found: %s", model_path);
      return 1;
   }
   /* Claude-070 load the model now, whatever the idle time, while the pipe opens */
   thread = CreateThread(NULL, 0, StartupThread, NULL, 0, NULL);
   if(thread) CloseHandle(thread);
   else InterlockedExchange(&startup_state, 1);	/* it loads with the first speech */
   thread = CreateThread(NULL, 0, IdleThread, NULL, 0, NULL);	/* always: IDLE can turn the unload on */
   if(thread) CloseHandle(thread);

   Log("Ready on %s%s%s", PIPE_NAME, play_mode ? " (play: SPEAK accepted)" : "", service_mode ? " (service)" : "");

   /* Claude-066 signed-in users may read and write; SYSTEM and administrators full access */
   ConvertStringSecurityDescriptorToSecurityDescriptorA("D:(A;;GRGW;;;AU)(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1, &sd, NULL);
   sa.nLength = sizeof(sa);
   sa.lpSecurityDescriptor = sd;
   sa.bInheritHandle = FALSE;

   if(service_mode) {
      service_status.dwCurrentState = SERVICE_RUNNING;
      service_status.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
      service_status.dwWaitHint = 0;
      SetServiceStatus(service_handle, &service_status);
   }

   while(!quit_requested) {
      pipe = CreateNamedPipeA(PIPE_NAME, PIPE_ACCESS_DUPLEX,
         PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,	/* Claude-066 no other computers */
         PIPE_UNLIMITED_INSTANCES, PIPE_BUFFER, PIPE_BUFFER, 0, sd ? &sa : NULL);
      if(pipe == INVALID_HANDLE_VALUE) {
         Log("CreateNamedPipe failed (%lu)", GetLastError());
         return 1;
      }
      if(ConnectNamedPipe(pipe, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) {
         thread = CreateThread(NULL, 0, ClientThread, pipe, 0, NULL);
         if(thread) CloseHandle(thread);
         else CloseHandle(pipe);
      }
      else CloseHandle(pipe);
   }

   if(sd) LocalFree(sd);
   return 0;
}

/* Claude-066 service stop: end the pipe loop (a dummy connection wakes ConnectNamedPipe) */
static DWORD WINAPI ServiceControl(DWORD control, DWORD type, LPVOID data, LPVOID context)
{
   HANDLE wake;

   (void)type; (void)data; (void)context;
   if(control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
      Log("Service stop");
      service_status.dwCurrentState = SERVICE_STOP_PENDING;
      service_status.dwWaitHint = 5000;
      SetServiceStatus(service_handle, &service_status);
      InterlockedExchange(&quit_requested, 1);
      Stop();
      wake = CreateFileA(PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
      if(wake != INVALID_HANDLE_VALUE) CloseHandle(wake);
      return NO_ERROR;
   }
   if(control == SERVICE_CONTROL_INTERROGATE) return NO_ERROR;
   return ERROR_CALL_NOT_IMPLEMENTED;
}

static VOID WINAPI ServiceMain(DWORD argc, LPSTR *argv)
{
   (void)argc; (void)argv;
   service_handle = RegisterServiceCtrlHandlerExA(SERVICE_NAME, ServiceControl, NULL);
   if(!service_handle) return;

   memset(&service_status, 0, sizeof(service_status));
   service_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
   service_status.dwCurrentState = SERVICE_START_PENDING;
   service_status.dwWaitHint = 60000;   /* model loading */
   SetServiceStatus(service_handle, &service_status);

   service_status.dwWin32ExitCode = RunServer() ? ERROR_SERVICE_SPECIFIC_ERROR : NO_ERROR;
   service_status.dwServiceSpecificExitCode = service_status.dwWin32ExitCode ? 1 : 0;
   service_status.dwCurrentState = SERVICE_STOPPED;
   service_status.dwControlsAccepted = 0;
   SetServiceStatus(service_handle, &service_status);
}

int main(int argc, char **argv)
{
   int i;
   SERVICE_TABLE_ENTRYA table[] = { { SERVICE_NAME, ServiceMain }, { NULL, NULL } };

   for(i=1; i<argc; i++) {	/* Claude-063 a number = threads, "play" = accept SPEAK; Claude-066 "service"; "idle<minutes>" */
      if(_stricmp(argv[i], "play") == 0) play_mode = 1;
      else if(_stricmp(argv[i], "service") == 0) service_mode = 1;
      else if(_strnicmp(argv[i], "idle", 4) == 0) idle_override = argv[i][4] ? atoi(argv[i] + 4) : IDLE_DEFAULT;
      else threads = atoi(argv[i]);
   }
   if(threads < 1) {	/* more threads than processors only slows it */
      SYSTEM_INFO si;
      GetSystemInfo(&si);
      threads = (si.dwNumberOfProcessors < THREADS_MAX) ? (int)si.dwNumberOfProcessors : THREADS_MAX;
      if(threads < 1) threads = 1;
   }
   if(idle_override > IDLE_MAX) idle_override = IDLE_MAX;
   if(idle_override < -1) idle_override = 0;

   if(service_mode) return StartServiceCtrlDispatcherA(table) ? 0 : 1;
   return RunServer();
}
