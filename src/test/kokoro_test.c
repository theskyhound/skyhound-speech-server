/* kokoro_test.c - speak one text through Kokoro (sherpa-onnx C API), 32- and 64-bit test. Claude-050
 *
 * Usage: kokoro_test [full] [voice_id] [threads] ["text"]
 *   full      use the full-precision model instead of the int8 one
 *   voice_id  0..27 are the English voices (default 3, af_heart)
 *   threads   CPU threads for the model (default 2)
 *
 * Prints model load time, generation time and real-time factor,
 * writes kokoro_test.wav next to the exe and plays it.
 */

#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sherpa-onnx/c-api/c-api.h"

#define INT8_DIR "kokoro-int8-multi-lang-v1_0"	/* run from the folder that holds the model folders */
#define FULL_DIR "kokoro-multi-lang-v1_0"

static const char *voice_names[] = {
   "af_alloy", "af_aoede", "af_bella", "af_heart", "af_jessica", "af_kore",
   "af_nicole", "af_nova", "af_river", "af_sarah", "af_sky",
   "am_adam", "am_echo", "am_eric", "am_fenrir", "am_liam", "am_michael",
   "am_onyx", "am_puck", "am_santa",
   "bf_alice", "bf_emma", "bf_isabella", "bf_lily",
   "bm_daniel", "bm_fable", "bm_george", "bm_lewis"
};

static double Seconds(LARGE_INTEGER a, LARGE_INTEGER b, LARGE_INTEGER freq)
{
   return (double)(b.QuadPart - a.QuadPart) / (double)freq.QuadPart;
}

int main(int argc, char **argv)
{
   int sid = 3;
   int threads = 2;
   const char *text = "The Skyhound Speech Server turns text into natural-sounding speech, one sentence at a time.";
   SherpaOnnxOfflineTtsConfig c;
   SherpaOnnxGenerationConfig g;
   const SherpaOnnxOfflineTts *tts;
   const SherpaOnnxGeneratedAudio *a;
   LARGE_INTEGER freq, t0, t1, t2;
   double load_s, gen_s, audio_s;
   char wav_path[MAX_PATH];
   char *p;
   const char *dir = INT8_DIR;
   char model[MAX_PATH], voices[MAX_PATH], tokens[MAX_PATH], data_dir[MAX_PATH], lexicon[MAX_PATH];

   if(argc > 1 && strcmp(argv[1], "full") == 0) {
      dir = FULL_DIR;
      argc--;
      argv++;
   }
   if(argc > 1) sid = atoi(argv[1]);
   if(argc > 2) threads = atoi(argv[2]);
   if(argc > 3) text = argv[3];
   if(threads < 1) threads = 1;

   sprintf(model, "%s\\%s", dir, (dir == INT8_DIR) ? "model.int8.onnx" : "model.onnx");
   sprintf(voices, "%s\\voices.bin", dir);
   sprintf(tokens, "%s\\tokens.txt", dir);
   sprintf(data_dir, "%s\\espeak-ng-data", dir);
   sprintf(lexicon, "%s\\lexicon-us-en.txt", dir);

   memset(&c, 0, sizeof(c));
   c.model.kokoro.model    = model;
   c.model.kokoro.voices   = voices;
   c.model.kokoro.tokens   = tokens;
   c.model.kokoro.data_dir = data_dir;
   c.model.kokoro.lexicon  = lexicon;
   c.model.kokoro.length_scale = 1.0f;
   c.model.num_threads = threads;
   c.model.provider = "cpu";
   c.max_num_sentences = 1;

   QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t0);
   tts = SherpaOnnxCreateOfflineTts(&c);
   QueryPerformanceCounter(&t1);
   if(!tts) {
      printf("Model failed to load: %s\n", model);
      return 1;
   }
   load_s = Seconds(t0, t1, freq);

   printf("Model: %s\n", model);
   printf("Model loaded in %.2f s, %d voices, %d Hz, %d threads\n", load_s,
      SherpaOnnxOfflineTtsNumSpeakers(tts), SherpaOnnxOfflineTtsSampleRate(tts), threads);
   printf("Voice %d (%s)\n", sid,
      (sid >= 0 && sid < (int)(sizeof(voice_names)/sizeof(voice_names[0]))) ? voice_names[sid] : "non-English");
   printf("Text: %s\n", text);

   memset(&g, 0, sizeof(g));
   g.sid = sid;
   g.speed = 1.0f;
   g.silence_scale = 0.2f;

   QueryPerformanceCounter(&t1);
   a = SherpaOnnxOfflineTtsGenerateWithConfig(tts, text, &g, NULL, NULL);
   QueryPerformanceCounter(&t2);
   if(!a || a->n <= 0) {
      printf("Generation failed\n");
      SherpaOnnxDestroyOfflineTts(tts);
      return 1;
   }
   gen_s = Seconds(t1, t2, freq);
   audio_s = (double)a->n / (double)a->sample_rate;
   printf("Generated %.2f s of audio in %.2f s (real-time factor %.2f)\n", audio_s, gen_s, gen_s / audio_s);

   GetModuleFileNameA(NULL, wav_path, sizeof(wav_path));
   p = strrchr(wav_path, '\\');
   if(p) strcpy(p + 1, "kokoro_test.wav");
   else strcpy(wav_path, "kokoro_test.wav");

   if(SherpaOnnxWriteWave(a->samples, a->n, a->sample_rate, wav_path)) {
      printf("Wrote %s, playing...\n", wav_path);
      PlaySoundA(wav_path, NULL, SND_FILENAME | SND_SYNC);
   }
   else printf("Could not write %s\n", wav_path);

   SherpaOnnxDestroyOfflineTtsGeneratedAudio(a);
   SherpaOnnxDestroyOfflineTts(tts);
   return 0;
}
