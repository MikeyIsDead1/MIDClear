MIDClear - one-knob vocal noise reduction VST3
==============================================
CPU only (no GPU, no internet, no extra files), mono + stereo, Windows VST3 (works in any DAW that loads VST3).
Crayon-drawn, deliberately simple: one big knob. LESS ... MORE.

USING IT
- Put it on a vocal track. Turn the knob up until the noise between phrases is gone, then back off a little.
- 0 %   = untouched (bit-for-bit your signal, just delayed by the plugin's latency).
- 50 %  = moderate cleaning (default).
- 100 % = maximum reduction (1.5x harder than the network's own default).
- Drag up/down, mouse wheel, Shift = fine, double-click = back to 50 %.
- Latency is about 20-22 ms at every sample rate; it is reported to the host, so your DAW keeps everything in time
  (REAPER does this automatically).
- After a transport restart the plugin keeps what it learned about your noise, so it doesn't "re-learn" each time.

HOW IT WORKS (and what it is not)
- The engine is RNNoise (Xiph / Mozilla, BSD-3), a small recurrent neural network that tells voice from noise in
  10 ms frames. It runs at 48 kHz; MIDClear resamples to 48 kHz and back (polyphase windowed-sinc, linear phase) for
  44.1 / 88.2 / 96 / 176.4 / 192 kHz projects.
- The knob scales how hard the network's per-band gains are applied (attenuation in dB x strength), instead of
  crossfading dry/wet, which would comb-filter. The network's own tracking is never disturbed by the knob.
- Stereo: each channel runs through its own network and the HIGHER gain per band is applied to both channels, so
  the stereo image can't move and a voice heard in either channel is kept.
- This is NOT Waves Clarity Vx, uses no Waves code, models or algorithms, and is not compared against it.

WHAT WAS MEASURED (synthetic test material - see "honest limits")  [Tests/EngineCore.cpp]
  Noise between phrases (steady state, after the network has heard the noise), average of hiss / room tone / fan hum:
      25 %  ->  about -11 dB        50 %  ->  about -22 dB
      75 %  ->  about -31 dB       100 %  ->  about -39 dB
  Sung test phrases (harmonic voice with vibrato + formants) came through within 0.1 dB at every setting.
  Latency reported = latency measured at 44.1, 48, 88.2, 96, 176.4 and 192 kHz. Output is bit-identical whatever
  block size the host uses. 0 % is an exact delayed pass-through. Stereo balance of a panned voice is preserved exactly.
  CPU: about 2 % of one core (mono) / 4 % (stereo) on the machine used for testing.

HONEST LIMITS - please read
1. RNNoise is trained on SPEECH. I found no published evaluation of it on singing, and I had no real vocal recordings
   to test, only synthetic sung phrases. Real singing (breathy passages, very high notes, whispers, sustained
   choral pads, heavy distortion) may be treated as noise or sound processed at high settings. Listen on your own
   vocals and tell me what you hear - that is the real test.
2. The first moments are the weakest: at a cold start (first time the plugin hears your noise) the first fraction of
   a second is reduced less (a few dB for flat white hiss, 30+ dB for room/fan noise). Hosts calling "reset" on play
   do NOT cause this - the plugin keeps what it learned.
3. Perfectly flat synthetic white noise is a hard case for this network: reduction depends strongly on its level
   (about -47 dB at -70 dBFS, -58 dB at -60, but only -9 dB at -50 and -2 dB at -40; -34 dB at -30). Real hiss is
   normally coloured and quieter, and the synthetic room-tone and fan-hum tests reduced strongly, but a very noisy
   (-40 to -50 dBFS) perfectly white hiss will not be removed well.
4. It removes noise between and under the voice; it does not remove reverb or other voices.
5. Frequencies above 20 kHz are removed in processed frames (as in stock RNNoise).
6. Windows build not compiled by the author (compiled and tested on Linux); if the GitHub build prints an error, send it.

INSTALL (no coding) - same routine as MIDDrum / MIDEsser / MIDComp76
1. Create a NEW repository on GitHub called MIDClear and upload everything inside this folder (including the hidden
   .github folder - if the Actions tab asks you to "set up a workflow yourself", paste in the contents of
   .github/workflows/build-windows.yml).
2. Actions tab > "Build MIDClear (Windows VST3)" > wait ~10 min > download "MIDClear-VST3-Windows".
3. Copy the MIDClear.vst3 FOLDER into C:\Program Files\Common Files\VST3, then Re-scan in REAPER.

OR BUILD ON YOUR PC
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
   cmake --build build --config Release --target MIDClear_VST3
   (needs Visual Studio 2022 "Desktop development with C++", CMake and Git; JUCE is downloaded automatically)

TESTS (optional):  cmake -S . -B build -DMIDCLEAR_BUILD_TESTS=ON   then build MIDClearCoreTest and MIDClearPluginTest.
  MIDCLEAR_REPORT=1 ./MIDClearCoreTest   prints the measurement tables above.

LICENCE
GPLv3 (LICENSE) because it uses JUCE's GPLv3 option - the full source must stay available to anyone you give the plugin
to; a public GitHub repository does that. RNNoise is BSD-3-Clause (third_party/rnnoise/COPYING); the changes made to it
are listed in NOTICE.txt. Upgrade path: RNNoise 0.2 has a newer model, but it is downloaded at build time from
media.xiph.org, so v0.1.1 (model included in the repository) was used so the build works offline and is fully testable.
