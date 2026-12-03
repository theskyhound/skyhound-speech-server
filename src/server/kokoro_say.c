/* kokoro_say.c - test client for the Skyhound Speech Server (SkyhoundSpeech.exe; was kokoro_server). Claude-050
 *
 * Usage: kokoro_say [-save file.wav] [-quiet] [-server] [voice_id] [speed] "text"
 *        kokoro_say stop | ping | status | quit | version | voices | idle [<minutes>]   (status: Claude-070)
 *
 * Claude-063: by default it sends AUDIO and plays the sound it gets back
 * (as an app would); -save also writes it to a WAV file; -server sends
 * SPEAK instead, so the server plays it (only when the server runs with "play").
 * -quiet gets the audio without playing it and prints how long the reply took.
 *
 * Plain Win32 pipe and waveOut calls only, the same calls an app makes.
 */

#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIPE_NAME "\\\\.\\pipe\\SkyhoundSpeech"
#define READ_CHUNK 65536

typedef struct BLOCK {
   WAVEHDR hdr;
   char *data;
   struct BLOCK *next;
} BLOCK;

/* Reads one whole pipe message; *size gets its length. Caller frees. */
static char *ReadMessage(HANDLE pipe, DWORD *size)
{
   char *buf = NULL, *grown;
   DWORD got;
   BOOL ok;

   *size = 0;
   for(;;) {
      grown = (char *)realloc(buf, *size + READ_CHUNK + 1);
      if(!grown) { free(buf); return NULL; }
      buf = grown;
      ok = ReadFile(pipe, buf + *size, READ_CHUNK, &got, NULL);
      *size += got;
      if(ok) break;
      if(GetLastError() != ERROR_MORE_DATA) { free(buf); return NULL; }
   }
   buf[*size] = 0;
   return buf;
}

static void WriteWav(const char *path, const char *pcm, DWORD bytes, int rate)
{
   FILE *fp = fopen(path, "wb");
   DWORD v;
   WORD w;

   if(!fp) { printf("Could not write %s\n", path); return; }
   fwrite("RIFF", 1, 4, fp); v = 36 + bytes; fwrite(&v, 4, 1, fp);
   fwrite("WAVEfmt ", 1, 8, fp); v = 16; fwrite(&v, 4, 1, fp);
   w = 1; fwrite(&w, 2, 1, fp);                 /* PCM */
   w = 1; fwrite(&w, 2, 1, fp);                 /* mono */
   v = rate; fwrite(&v, 4, 1, fp);
   v = rate * 2; fwrite(&v, 4, 1, fp);
   w = 2; fwrite(&w, 2, 1, fp);
   w = 16; fwrite(&w, 2, 1, fp);
   fwrite("data", 1, 4, fp); v = bytes; fwrite(&v, 4, 1, fp);
   fwrite(pcm, 1, bytes, fp);
   fclose(fp);
   printf("Wrote %s\n", path);
}

int main(int argc, char **argv)
{
   HANDLE pipe;
   DWORD mode = PIPE_READMODE_MESSAGE, n, size;
   char *request, *msg;
   const char *text = NULL, *save = NULL;
   int sid = 3, server = 0, quiet = 0, rate = 24000, a = 1, done, count;
   double speed = 1.0;
   HWAVEOUT wave = NULL;
   WAVEFORMATEX wf;
   BLOCK *first = NULL, *last = NULL, *b, *next;
   char *all = NULL;
   DWORD all_bytes = 0, start;

   if(argc < 2) {
      printf("Usage: kokoro_say [-save file.wav] [-quiet] [-server] [voice_id] [speed] \"text\" | stop | ping | status | quit | version | voices | idle [<minutes>]\n");
      return 1;
   }

   if(!WaitNamedPipeA(PIPE_NAME, 2000)) {
      printf("Kokoro server is not running.\n");
      return 1;
   }
   pipe = CreateFileA(PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
   if(pipe == INVALID_HANDLE_VALUE) {
      printf("Could not open the pipe (%lu).\n", GetLastError());
      return 1;
   }
   SetNamedPipeHandleState(pipe, &mode, NULL, NULL);

   if(argc == 2 && (_stricmp(argv[1], "stop") == 0 || _stricmp(argv[1], "ping") == 0 || _stricmp(argv[1], "status") == 0 || _stricmp(argv[1], "quit") == 0
                    || _stricmp(argv[1], "version") == 0 || _stricmp(argv[1], "voices") == 0 || _stricmp(argv[1], "idle") == 0)
      || (argc == 3 && _stricmp(argv[1], "idle") == 0)) {
      request = (char *)malloc(64);
      sprintf(request, "%.8s%s%.8s", argv[1], argc == 3 ? " " : "", argc == 3 ? argv[2] : "");
      _strupr(request);
      WriteFile(pipe, request, (DWORD)strlen(request), &n, NULL);
      msg = ReadMessage(pipe, &size);
      if(msg) { printf("%s\n", msg); free(msg); }
      free(request);
      CloseHandle(pipe);
      return 0;
   }

   while(a < argc && argv[a][0] == '-') {
      if(_stricmp(argv[a], "-save") == 0 && a + 1 < argc) { save = argv[a + 1]; a += 2; }
      else if(_stricmp(argv[a], "-server") == 0) { server = 1; a++; }
      else if(_stricmp(argv[a], "-quiet") == 0) { quiet = 1; a++; }
      else break;
   }
   if(argc - a >= 3) { sid = atoi(argv[a]); speed = atof(argv[a + 1]); text = argv[a + 2]; }
   else if(argc - a == 2) { sid = atoi(argv[a]); text = argv[a + 1]; }
   else if(argc - a == 1) text = argv[a];
   if(!text) { printf("No text.\n"); return 1; }

   request = (char *)malloc(strlen(text) + 64);
   sprintf(request, "%s %d %.2f %s", server ? "SPEAK" : "AUDIO", sid, speed, text);
   if(!WriteFile(pipe, request, (DWORD)strlen(request), &n, NULL)) {
      printf("Write failed (%lu).\n", GetLastError());
      return 1;
   }
   free(request);

   start = GetTickCount();
   count = 0;
   while((msg = ReadMessage(pipe, &size)) != NULL) {
      if(size >= 7 && strncmp(msg, "FORMAT ", 7) == 0) {
         rate = atoi(msg + 7);
         memset(&wf, 0, sizeof(wf));
         wf.wFormatTag = WAVE_FORMAT_PCM;
         wf.nChannels = 1;
         wf.nSamplesPerSec = rate;
         wf.wBitsPerSample = 16;
         wf.nBlockAlign = 2;
         wf.nAvgBytesPerSec = rate * 2;
         if(!quiet && waveOutOpen(&wave, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) wave = NULL;
         free(msg);
      }
      else if(size >= 4 && memcmp(msg, "PCM\n", 4) == 0) {
         count++;
         if(save) {
            char *grown = (char *)realloc(all, all_bytes + size - 4);
            if(grown) { all = grown; memcpy(all + all_bytes, msg + 4, size - 4); all_bytes += size - 4; }
         }
         if(wave) {
            b = (BLOCK *)calloc(1, sizeof(BLOCK));
            b->data = msg;                       /* freed after playback */
            b->hdr.lpData = msg + 4;
            b->hdr.dwBufferLength = size - 4;
            waveOutPrepareHeader(wave, &b->hdr, sizeof(WAVEHDR));
            waveOutWrite(wave, &b->hdr, sizeof(WAVEHDR));
            if(last) last->next = b; else first = b;
            last = b;
         }
         else free(msg);
      }
      else {
         printf("%s (%d sentences)\n", msg, count);
         if(quiet) printf("Reply took %lu ms\n", GetTickCount() - start);
         if(wave && strcmp(msg, "STOPPED") == 0) waveOutReset(wave);   /* stop what is queued too */
         free(msg);
         break;
      }
   }
   CloseHandle(pipe);

   if(wave) {
      do {
         done = 1;
         for(b=first; b; b=b->next) if(!(b->hdr.dwFlags & WHDR_DONE)) { done = 0; break; }
         if(!done) Sleep(20);
      } while(!done);
      for(b=first; b; b=next) {
         next = b->next;
         waveOutUnprepareHeader(wave, &b->hdr, sizeof(WAVEHDR));
         free(b->data);
         free(b);
      }
      waveOutClose(wave);
   }

   if(save && all) WriteWav(save, all, all_bytes, rate);
   free(all);
   return 0;
}
