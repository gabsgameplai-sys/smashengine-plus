# Survey: sound effects, voices and music across the five games

*2026-09-28. Research only. No audio was played or extracted. Header-inspection scripts and
metadata listings are in `/tmp/smashengine/audio-survey/<game>/`. Audio is tier 2 (DESIGN §1.1):
match the behaviour, deviate slightly where that's better.*

Numbers marked **(v)** were checked against our copies (ROM, ISOs, WUA, data.arc) or the decomp.
Numbers marked **(u)** are unverified inference.

## 0. Where we are

- **Contract (as built).** `sim_emit(w, e, kind, args, n)` produces a `SimEvent {tick, entity, seq,
  game, kind, nargs, args[8]}` (engine/core/sm_sim.h:36-53, sm_sim.c:137). A NULL sink drops it.
- **Update (as built, §5):** the shared layer (`engine/audio/`) consumes the events through the
  session's presentation hooks, the app plays them through one SDL3 stream, and Melee is wired end
  to end (sim events, its sound driver, its music), checked play for play against Dolphin. The table
  below is the survey's starting point; Melee's row is superseded by §5.
- **Nothing consumed events (at the survey).** No frontend or session code attached `Sim.events`, slosh's
  `fx.c` hadn't been ported (FRONTEND §3.4), and there was no SDL audio anywhere in `engine/`.
- **Per-game trigger status (at the survey):**

| Game | Script sound ops today | Hit sound fields |
|---|---|---|
| SSB64 | **Dropped at translation** (ssb64_script.c:166: ops 14-20) | Decoded into `hb->game = kind<<4\|level` (ssb64_hit.c:264), never emitted |
| Melee | **Emitted**: `MELEE_SOP_COSMETIC` → `sim_emit(kind = w0>>26, raw words)` (melee_game.c:949); items `0x40\|op` (melee_item.c:336) | Stored in `hb->part/target` (melee_hit.c:563), never emitted |
| Brawl | **Emitted** for the threads that run: `BRAWL_SOP_COSMETIC` → `sim_emit(kind = ev>>16, args)` (brawl_psa.c:761). But brawl_match.c:457-465 only translates the *main* and *other* subaction threads, and the **sfx thread holds ~96% of a fighter's sound events** (Mario: 412 of 424) | In the hitbox flags word (PSA 06 00: level bits 6-7, type bits 9-13), not decoded |
| Smash 4 | `sound.bin` is loaded (sm4sh_fighter.c:55) but **never translated into match assets** (sm4sh_match.c:467-475 builds only game and expression) | Hitbox args 19/20 (SFXLevel, SFXType) dropped in op_hitbox (sm4sh_hit.c:41-87) |
| Ultimate | `sound_*` scripts **not loaded** (ult_match.c ~183-205: game and expression only); `ULT_SOP_COSMETIC` is ignored except `slope!` (ult_game.c:233) | ATTACK's sound level/attr not kept (ult_hit.c:59) |

## 1. Per-game summary

| | SSB64 | Melee | Brawl | Smash 4 | Ultimate |
|---|---|---|---|---|---|
| **Engine** | libultra n_audio. BGM on N_ALCSPlayer (compressed MIDI); SFX on HAL's own "FGM" script player (n_env.c ~3746-5458) | HSD AX driver: `.sem` script VM (axdriver.c) over the synth (synth.c) and the AX DSP | NW4R snd (SoundArchivePlayer; ogws decomp `src/nw4r/snd`, CC0) plus game layers sndSystem / soSoundModuleImpl | Namco nus3 runtime (no decomp) | Namco nus3 runtime (no decomp) |
| **SFX/voice data** | `B1_sounds2.ctl/.tbl` (322 VADPCM waves, 3.0 MB) plus `fgm.ucd` (695 scripts), `fgm.tbl` (464 articulations), `fgm.unk` (100 LFOs) **(v)** | `audio/us/*.ssm`: 55 banks, 21.7 MB, 1534 sounds (1401 mono, 133 stereo, 31 loop) plus `audio/us/smash2.sem` (4035 scripts) **(v)** | `sound/smashbros_sound.brsar`: 106.8 MB, 10,348 sounds (9,457 RWSD, 520 RSEQ, 371 STRM), 73 banks, 325 groups, 7 players **(v)** | 370 `.nus3bank` in dt/ls, 278.6 MB, 19,580 tones / 9,226 streams (fighter/*/sound, sound/se, stage/*/sound) **(v)** | 2,777 bank pairs `sound/bank/**/{se,vc}_*.nus3audio` (2.3 GB incl. costume copies) + `.nus3bank` (params) + `.tonelabel` **(v)** |
| **SFX codec** | N64 VADPCM (order 2, 2-4 predictors) | GC DSP ADPCM | Wii DSP ADPCM (8,071 waves, 82 MB) | IDSP (Namco DSP ADPCM wrapper, big-endian) only; no BNSF/Opus **(v)** | IDSP **(v)** |
| **Music** | `S1_music.sbk`: 47 compressed-MIDI sequences on `B1_sounds1` (43 instruments, 117 waves) **(v)** | `audio/*.hps`: 98 files, 223.5 MB, 32 kHz stereo DSP ADPCM, block chains, 54 loop **(v)** | `sound/strm/*.brstm`: 314 files, 1.07 GB, 32 kHz stereo DSP ADPCM, 287 loop; plus 4 RSEQ BGMs **(v)** | `content/sound/bgm/`: 593 loose IDSP `.nus3bank` (base 532 + update 61), 3.04 GB, mostly 47,999 Hz stereo **(v)** | `stream:/sound/bgm/`: 1,243 `.nus3audio`, 1.47 GB, Namco "OPUS" wrapper around Switch Opus, 48 kHz **(v)** |
| **Script → sound** | Motion ops 14-20 (1 word, `op<<26 \| id`): PlayFGM, Loop SFX play/stop, Voice, LoopVoice, FGM-store (swing), SmashVoice (ftdef.h:929, ftmain.c:ftMainParseMotionEvent) | Subaction 0x11 SFX (behaviour, id, vol, pan), 0x12 SmashVoice, 0x26 RandomSFX (up to 6 ids), 0x27 PositionalSFX (ftaction.c) | PSA 0A00-0A0A (sound id = brsar index **(v)**), 0C0B/0C19/0C1D/0C1F voice clips (no args: game picks from the fighter's Misc Sound Lists) | ACMD sound.bin: Sound_Effect[1-4], Stop, Transient, PLAY_SE_NO_3D, Low_Voice_Clip, PLAY_FLY_VOICE, … (gen/sm4sh_acmd.h); id = `slot<<16 \| tone`, `0x8000_00NN` = .sqb sequence **(v)** | `sound_*` ACMD: PLAY_SE 29,680 calls, STOP_SE 4,408, PLAY_SEQUENCE 3,113, … (hash40 labels) **(v)** |
| **Random voices** | SmashVoice draws the **gameplay RNG** (`syUtilsRandIntRange`, ftmain.c:393) | 0x12, 0x26, ft_PlaySFX pitch roll (ids 332-370), 0x27 dir 0 and alt BGM all draw the **gameplay RNG** `HSD_Randi` | Misc Sound Lists (Mario L2: 380-383 + filler 426); whether the pick draws sim RNG is **(u)** | `.sqb` weighted picks incl. silence (Mario seq 7: Attack01-04 + none, 20% each) **(v)** | `.sqb` weighted picks (seq_mario_rnd_attack: attack01-04 + one unnamed hash at 20 each) **(v)** |
| **Hit sound** | `dFTMainHitCollisionFGMs[kind][level]` (8×3), cuts the swing sound, panned at the attacker (ftmain.c:2107) | `lbColl_803B9880[kind*3+sev]` (14×3); 141-143 on invincible targets (lbcollision.c:lbColl_80005BB0, ftcoll.c:ftColl_80078384) | playHitSE on collision from hitbox level/type (soSoundModuleImpl) | SFXLevel/SFXType → common SE; mapping unknown (commonsoundtable.csb?) | ATTACK_SOUND_LEVEL_* / COLLISION_SOUND_ATTR_*; mapping unknown |
| **Limits** | 24 FGM players, no stealing (NULL when full); 16 phys / 24 virt voices; exclusion groups by priority (op 0xDE) | 0x60 virtual voices, AX priority steals lowest; per-owner "tracks" cut the previous sound (voice, swing…) | Per-player max sounds (chara 16, bgm 2 …) drop lowest priority (snd_SoundPlayer.cpp:320); 96 AX voices | `soundprioritytable_*.spt` **(u)** | `sound_prioritytable_fighter.spt` **(u)** |
| **Pan / volume** | Pan from x: `64 - clamp(x/8000*60, ±60)` (lbcommon.c:725); FGM vol/pan/pitch envelopes plus LFOs | Script SFX use a fixed pan (0x40) unless it's a sound object (0x27: pan by x across the camera, lbAudioAx_800251EC) | NW4R 3D actor: log/linear distance decay, pan = x·0.9 (Sound3DManager.cpp:100-257) | DTON presets SE_3D / SE_2D / VOICE; TONE floats **(u)** | PLAY_SE (3D) vs PLAY_SE_NO_3D; nus3bank TONE layout **(u)** |
| **Stage music** | `MPGroundData.bgm_id` (mptypes.h:196); Mushroom Kingdom's hurry song at ≤30 s (ifcommon.c:2498) | StageParam main/alt/SD; alt 1/12 or weighted, forced by holding L/R (Ground_801C24F8, gmvs.c:fn_8016E5C0) | `sound/bgmdata/snd_bgm.dat`: 235 songs in 43 My Music lists with default weights **(v)**; stage→list **(u)** | `sound/config/bgm_mymusic.mmb` (94 stages, rarity) + `bgm_property.mpb` (loop points) (Sm4shExplorer Sm4shMusic) | `ui_stage_db` → `ui_bgm_db` playlists (incidence weights) → `stream_property` → nus3audio name **(v)** |
| **Crowd / announcer** | ftpublic.c chants; 65 `nSYAudioVoiceAnnounce*` | crowdsfx.c gasps by knockback, cheers, the fighter's chant at high damage; nr_* narrator banks | `snd_se_Audience_*`, `snd_vc_ouen_<F>`, ftAudienceImpl::checkCheer; 119 narration sounds | `snd_vc_<F>_ouen`, audience_ouen_param.bin, narration_param.bin | `vc_<f>_cheer`, sound/bank/narration (20) |
| **Behaviour spec from** | Decomp (tier 1) | Decomp (tier 1) | ogws for the engine (tier 1 for the library); BrawlFuncMap / BrawlCrate / pm-hax for the game layer (tier 4) | Data files (tier 3) + Sm4shExplorer / vgmstream (tier 4) | Data files (tier 3) + ACMD extraction + ARCropolis / vgmstream (tier 4) |
| **Own C decoders (est.)** | VADPCM ~130; ctl/tbl/sbk ~250; FGM engine ~800; CSP sequencer + synth ~1.2k; mixer/reverb ~600. **~3k** | DSP ADPCM ~90; ssm ~80; hps ~140; sem VM ~220; lbAudio layer (ids, tracks, remaps, sound objects) ~250; voices ~350. **~1.1-1.3k** | brsar INFO/SYMB/groups ~300; RWSD ~150; DSP ~80 (shared); voice + ADSR + 3D ~400; player limits ~150; brstm ~250. **~1.3-1.6k**, plus RSEQ/RBNK ~1.4k only for codec calls, Pictochat and 4 BGMs | IDSP ~50 + shared DSP; nus3bank TOC/TONE/PACK ~80; sqb ~40; soundlabeltable ~30. **~250-300** | nus3audio ~100; IDSP (shared); OPUS wrapper ~150 + **libopus** (BSD-3, already at /opt/homebrew/lib); tonelabel ~30; sqb ~60; nus3bank TONE ~200. **~600-800** |
| **Existing tools** | Decomp `tools/` (Python: audio_codec.py VADPCM, decode_ctl.py, extract_fgm.py, cseq↔mid), no licence file; mupen64plus-rsp-hle alist_naudio.c (GPL-2) as the DSP reference | vgmstream (ISC: .hps, .ssm); HSDRawViewer (MIT: SSM/SEM editors); m-ex (no licence) | BrawlCrate (LGPL-3: all formats); ogws (CC0); vgmstream (brstm) | vgmstream nus3bank.c (ISC); Sm4shExplorer (no licence file); Sm4sh-Tools (MIT parts) | nus3audio-rs (MIT); vgmstream (ISC: idsp_namco, opus_nus3); smash-arc/hash40 (MIT) |

The shared pieces are small. One **DSP ADPCM** decoder covers Melee, Brawl, Smash 4 (IDSP) and
Ultimate SFX (IDSP). **VADPCM** is SSB64 only, **Opus** is Ultimate music only (link libopus),
and the one real synthesiser is SSB64's BGM. We write the parsers ourselves and treat the tools
above as specs (DESIGN §2); nothing needs to be vendored except libopus.

## 2. Per-game notes

### SSB64
Sources: `~/decomps/ssb64` src/sys/audio.c, src/libultra/n_audio/n_env.c, src/ft/ftmain.c,
ftparam.c. The decomp's own write-ups (`MUSIC_AND_SFX_DISCOVERIES.md`, `audio.md`) have errors:
- FGM op 0xD3 is the priority.
- 0xDE is an exclusion group.
- LFO periods are counted in 184-sample FGM ticks (~5.75 ms), not 30 fps frames.

- **ROM (v):**

| File | ROM offset | Size (B) |
|---|---|---|
| S1_music.sbk | 0xB277B0 | 159,248 |
| B1_sounds1.ctl | 0xB4E5C0 | 26,400 |
| B1_sounds1.tbl | 0xB54CE0 | 1,141,104 |
| B1_sounds2.ctl | 0xC6B650 | 64,416 |
| B1_sounds2.tbl | 0xC7B1F0 | 2,998,752 |
| fgm.unk | 0xF573D0 | 2,080 |
| fgm.tbl | 0xF57BF0 | 11,728 |
| fgm.ucd | 0xF5A9C0 | 19,232 |

  That's 4.2 MiB of audio in all. The layout matches smashbrothers.us.yaml:2008-2044.
- **Timing.** Output is 32 kHz. One audio frame is rendered per VI (552 samples). FGM starts are
  quantized to 184-sample slots of the *next* audio frame, so latency is about 2-3 video frames
  (u). BGM requests are applied by the audio thread over several ticks (audio.c:1095-1140).
- **Handles.** `ftParamPlayVoice/StopVoice`, `PlayLoopSFX/StopLoopSFX`. Loop SFX stop on every status
  change unless `FTSTATUS_PRESERVE_LOOPSFX` (ftmain.c:4531). A hit stops the attacker's stored
  swing sound (`fp->p_sfx`). Our events need these (entity, slot) handles.
- **RNG.** SmashVoice (op 20) draws the gameplay RNG. Per ARCHITECTURE §4.6 that coupling isn't
  reproduced: the sim draws `rng_cosmetic` and emits the chosen id. The FGM player's own
  random LFOs are presentation (n_env.c:4570).

### Melee
Sources: `~/decomps/melee` lb/lbaudio_ax.c, sysdolphin/baselib/axdriver.c, synth.c,
ft/ft_0877.c, ft_0881.c, ftaction.c, sfx/crowdsfx.c, gr/ground.c, lb/lbcollision.c.
- **IDs.** An SFX id is `bank*10000 + index` (HSD_AudioSFXStartParam). `ssm_files[55]` maps banks to
  files. The `.sem` index is `bank_start[id/10000] + id%10000` (AXDriver_8038DA70).
- **The .sem VM** is the per-sound behaviour.
  - Ops: wait, play sample, loop count/back, priority, volume, pan, pitch (cents), reverb/aux sends, end, key-off.
  - One op per 32-bit word; scripts average 7.2 words.
  - There's no randomness in it: that lives in game code.
- **Fighter wrappers.** Tracks `0x1E/0x2A/0x36/0x42/0x4E/0x5A/0x72 + 2*port + sub`: a new sound on a
  track keys off the previous one. That is the only per-owner voice limit. `ft_80087D0C` remaps
  ids for giant/tiny (+1/+2), metal (+3), Nana (±0x66) and Kirby copies, so the presentation needs
  that fighter state in the event.
- **Dedupe.** `lbAudioAx_80024DC4` suppresses a repeat of the same sound within 10 frames (16 slots).
- **Star/hammer.** Loop SFX 0x84/0x85, and BGM is ducked to 0.2 while one plays (lbAudioAx_80027DF8).
- **Disc (v).**
  - SSM: header `{hdr_size, data_size, count, base_id}`, then per sound `{nchan, rate}` plus 0x40 per
    channel (AXPBADDR + coefs + loop context). Rates: 32k ×994, 16k ×277, 12k ×107, other.
  - HPS: `" HALPST"`, rate, nchan, per-channel coefs at 0x10, blocks from 0x80 (0x20 header:
    size, end nibble, next offset (-1 = end, backwards = loop), per-channel ps/yn1/yn2).
- **RNG.** 0x12, 0x26, the pitch roll on ids 332-370, 0x27 dir 0 and the alt-BGM roll all draw
  `HSD_Randi`. As for SSB64: `rng_cosmetic` in the sim, and emit the result.

### Brawl
Sources:
- ogws `src/nw4r/snd` (Wii Sports; same RSAR 1.3 / RWSD 1.2 readers as Brawl's disc) for the engine.
- BrawlFuncMap.map (687 `nw4r3snd` symbols; soSoundModuleImpl at 0x80760bf4, sndSystem, sndBgmRateSystem).
- BrawlHeaders `so/sound/so_sound_module_impl.h`.
- BrawlCrate DataMiscNode.cs:2370 (Misc Sound Lists).
- pm-hax Events.txt:365-432.
- **brsar (v).** Players: system 8, versus_common 16, chara 16, stage 16, item 16, ADV 16, bgm 2.
  - Every RWSD sound is 1 track, 1 note, with no randomizer.
  - Fighter SE/voice ids are contiguous ranges per fighter (Mario se 266-376, vc 377-427). Common SE live in group 0 (joucyu).
  - RSEQ is never used for fighter SE or voice: 466 are Snake/Star Fox codec calls, plus Pictochat, items and 4 BGMs.
- **Events.** 0A03 stops a sound by id. 0A02 is transient (it ends with the animation). Status
  sounds stop on status change (notifyEventChangeStatus 0x80761f50). So the presentation keeps an
  (entity, sound id) handle table and needs subaction/status-change notifications, which it can
  get from events or read from the confirmed World.
- **Open:** whether the voice-list pick (0C0B …) draws the sim's `randi`. If it does, the oracle
  feed (brawlsim.c:168) will show it, and the draw must stay in the sim with a named purpose.
- **Music (v).** `snd_bgm.dat` has 235 entries of `{songId, default frequency, list 0..42}`. Song
  ids are brsar indices (0x26F9 = snd_bgm_X01_MAINTHEME). Which list a stage uses is in
  `sndBgmRateSystem::setupBGMList` 0x80078990 / `Stage::getBgmID` (u).

### Smash 4
Sources:
- The data files.
- `engine/games/sm4sh/gen/sm4sh_acmd.h` (SALT CMD_INFO names).
- Sm4shExplorer Plugins/Sm4shMusic (PropertyFile.cs, MyMusicFile.cs, DB/BGMStageDB.cs).
- vgmstream src/meta/nus3bank.c.

- **nus3bank (v).** `NUS3`, `BANKTOC` (7 sections: PROP, BINF (name, bank id: se_Mario 2004,
  vc_Mario 6001), GRP (673 mixer groups, identical in every bank), DTON (presets Default, SE_3D, SE_2D,
  VOICE), TONE (entries; name at +0x0D, PACK offset/size, then floats of unknown meaning), JUNK, PACK).
- **Sound id (v on Mario's 323 sound ops).** `soundlabeltable.bin` row (slot) `<<16 | tone`: slot 0
  = common SE (2000), 2 = se_Mario, 0x5E = vc_Mario. `0x8000_00NN` is sequence NN of
  `soundseq_<f>.sqb`, a weighted random pick including silence. Marth's `0x80280000` doesn't fit that
  reading, so treat it as (u).
- **MSC.** Mario's status scripts carry no sound-id constants (u: it goes through unnamed syscalls).
- **Music.** `bgm_mymusic.mmb` (per stage: bgm id, rarity, …) and `bgm_property.mpb` (loop
  points, duration). Only the magic and count have been read.

### Ultimate
Sources:
- The data files through ultx / smash-arc.
- The ACMD extracted by `tools/ultimate_acmd_extract.py` into `cache/ultimate/acmd/*.acmd` (98 modules; 23,397 `sound_` scripts).
- ARCropolis NUS3Audio patching docs.
- coolsonickirby's audio doc.
- vgmstream src/meta/opus.c (`init_vgmstream_opus_nus3`).
- **nus3audio (v)** (little-endian): `NUS3`, `AUDIINDX` count, `TNID`, `NMOF`, `ADOF` (off, size), `TNNM` names,
  `JUNK`, `PACK`. se_mario has 44 IDSP entries; vc_mario has 37 IDSP entries (48 kHz; knockout at 22,050 Hz).
- **Label → tone (v).** `.tonelabel` = `{1, count, [crc32, len, index, 0]…}`, sorted by crc, and
  `(len<<32)|crc` is hash40(label). So an ACMD hash → tonelabel index → nus3audio slot.
  - Of Mario's 105 distinct SE hashes, 104 resolve (se_mario 40, se_common 40, vc_mario 24).
  - Every PLAY_SEQUENCE hash is a `seq_*` in `sound/sequence/fighter/mario.sqb` (v).
- **nus3bank** holds only parameters in Ultimate (its PACK is a placeholder WAVE). The TONE record
  layout (volume/pitch/pan) is **(u)**. Take it from vgmstream/community editors before relying on it.
- **Music (v).** `ui_stage_db.bgm_set_id` → `ui_bgm_db` playlist (order/incidence per setting) →
  `stream_set` → `stream_property.data_name0` = the nus3audio name. `stream_property.end_point`
  ("00:00:33.869" for a01_smb_chijyou) doesn't match the header's loop end (109.8 s): unresolved.
  - BGM header: 5,269,164 samples, loop 1,502,745..5,268,902, 2 ch.
- **Stateful calls.**
  - STOP_SE (4,408) and SET_PLAY_INHIVIT (949) need a handle / inhibit window per (entity, label).
  - PLAY_STATUS sounds end with the status.
  - 24 sound calls sit in *game* scripts, so the game thread must emit too.
  - Status-script (native) sounds such as `SoundModule::play_se` in Rust weren't surveyed.

## 3. Handling (CLAUDE.md, DESIGN §2)

Game audio is an extracted asset:
- Decoded or re-packed audio only ever goes under the cache root `$SM_CACHE_DIR/<game>/sound/`, through `sm_cache`. The main checkout's `cache/` links there.
- None exists yet (Ultimate's cache has `labels/Hashes`, which names every sound file).
- Better still, keep the game's ADPCM in the cache and decode at load. It's small, and it keeps the
  cache a pure function of the dump.
- The repo only ever holds code, the survey and claims. Audio is presentation-only, so it is not in
  `MatchAssets` and not in `match_assets_hash`. A peer without a game's audio simply hears silence
  for it, which is slosh DESIGN §11.5's "layer 3 is local".

## 4. Recommended plan

### 4.1 The shared audio layer (presentation side, `engine/frontend/audio/`)

1. **Event queue: port slosh `src/fx.c`** (293 lines) as the consumer of `Sim.events`, with slosh's two key kinds:
   - An **event key** `(tick, entity, seq)`. It is confirmed when a resim re-emits it and cancelled
     when a resim up to its tick doesn't. `fx_consume` runs after every step, `fx_rollback` after
     every restore.
   - An **entity key** (slot + generation) for sounds bound to a live entity or state. Don't judge an
     entity-keyed sound before its spawn tick has been resimulated (slosh fx.c notes).

   Cancel = a 2 ms fade (slosh audio.c). A natural end plays out. The session attaches the sink,
   and the frontend owns the queue.
2. **Handles.** Stop events (SSB64 StopLoopSFX, Melee key-off tracks, Brawl 0A03, Sm4sh/Ult STOP_SE)
   are events too, so they are confirmed and cancelled like starts:
   - a stop that a rollback un-happens must let the sound resume, or at least not stay stopped for good;
   - the simplest correct rule is that a stop is applied only when it is **confirmed**, and a
     predicted stop just ducks the sound.

   Per-owner slots (SSB64 voice/loop slots, Melee tracks, Brawl (entity, id), Ult labels) live in
   the per-game presentation adapter, keyed by entity.
3. **State-bound sounds** (loops stopped on status change, Brawl 0A02 transient, Ult PLAY_STATUS).
   The adapter reads the *confirmed* World's entity state per tick, or the sim emits a cheap
   "status changed" event. Prefer the event: the presentation never reads sim internals except
   positions.
4. **Mixer.** One SDL3 audio stream at 48 kHz.
   - Push model, topping up about 50 ms per render frame, with no callback thread (slosh audio.c).
   - Up to 64-96 voices of `{pcm source, rate ratio, vol, pan, loop}` and linear resampling.
   - Per-game **voice policies** are small functions over this: SSB64 exclusion groups and a
     24-player cap, Melee tracks and AX priority stealing, NW4R per-player caps with lowest-priority
     drop, nus3 priority tables.
   - Sources are **decoders behind one interface**: `pcm16`, `dsp_adpcm` (shared by four games),
     `vadpcm`, and `opus` via libopus. Streams (hps, brstm, loose IDSP BGM, Ult Opus) decode
     incrementally with loop points.
5. **Positions.** 3D pan and volume (SSB64 x-pan, Melee sound objects, NW4R 3D, Ult 3D SE) need the
   emitting entity's position per render frame. Take it from the latest World, which the renderer
   already reads, not from the event. The event records the owner. This is presentation only.
6. **Music (slosh DESIGN §11.5).**
   - Track *selection* is a sim-side draw on `rng_cosmetic`, or a `MatchDesc` field chosen at match setup (preferred: the choice is made once, before tick 0, from the stage's list and weights).
   - Playback is local and runs on the audio clock.
   - Anything the sim switches mid-match (SSB64's hurry song, sudden death, Melee star/hammer ducking) is an event.
   - Never advance anything on the decoder reporting "done".

### 4.2 Sim-side rules (every game module)

- Emit the **resolved** choice.
  - Any random pick the original makes from gameplay RNG (SSB64 op 20; Melee 0x12, 0x26, pitch roll, 0x27 dir 0) is drawn in the sim from `rng_cosmetic` with a named purpose, and the event carries the chosen id and pitch.
  - This keeps a resim's event identical, so it confirms instead of flickering.
  - The coupling to gameplay RNG is dropped (ARCHITECTURE §4.6); record it in each game's divergences.toml when the code lands.
  - Where the original picks in the sound layer (Sm4sh/Ult `.sqb`, Brawl voice lists if they turn out not to use `randi`), the presentation may pick with local RNG. Keying by the event means the pick happens once.
- **Hit sounds** become events from Resolve: `(kind, level, flags such as target invincible,
  attacker)`. They can't be read back from `HitEvent` later, because hitboxes are cleared.
- **Fast-forward** (entering a move mid-animation) skips sound ops in every game: SSB64
  ftMainUpdateMotionEventsForward, Melee's skip table, Ult `is_excute`. Emitting only from executing threads already does this.
- Cosmetic threads that are currently not loaded (Brawl sfx/gfx, Sm4sh and Ult sound/effect) become
  extra script threads, still inside `SM_SCRIPT_THREADS_MAX` 8. Their cost is small, but they re-run on
  every resim. Measure it against FRONTEND's rollback budget.
- A `--no-audio` harness path keeps the sink NULL, and traces stay byte-identical: events never feed
  back into the sim, and `rng_cosmetic` is already separate.

### 4.3 Order of work

1. **Melee first.**
   - It already emits (0x11, 0x12, 0x26, 0x27 as raw words).
   - The decomp specifies everything, including the `.sem` VM.
   - The codec is plain DSP ADPCM, which three other games reuse.
   - The work is about 1.2k lines.
   - Steps:
     - (a) Port fx.c and attach the sink in fsession.
     - (b) Mixer plus the DSP ADPCM and .ssm loader, reading from the ISO at match setup and cached under `smashengine_cache/melee/sound/`.
     - (c) The `.sem` VM plus the lbAudio layer (tracks, id remaps, dedupe).
     - (d) Move the 0x12/0x26 draws to `rng_cosmetic` with emitted ids, and add hit-sound events.
     - (e) `.hps` BGM from StageParam, chosen at setup.
   - That tests the rollback confirm/cancel path end to end with real content.
2. **Smash 4, then Ultimate.**
   - They are cheap once DSP exists: IDSP plus a parser, about 300 lines for Smash 4.
   - Ultimate needs about 700 lines, plus libopus for music.
   - Their id → tone chains are verified (the soundlabeltable slot for Smash 4; hash40 → tonelabel for Ultimate).
   - The work is mostly sim-side: load the sound script as a third thread and emit.
3. **Brawl.**
   - Steps:
     - Translate the sfx thread.
     - Add the brsar reader, RWSD, 3D pan, per-player caps and BRSTM (~1.5k lines).
     - Settle the voice-list RNG question with a probe trace first.
   - Defer RSEQ/RBNK (codec calls, Pictochat, 4 BGMs), about 1.4k lines, until those are wanted.
4. **SSB64 last**, even though it's tier 1 for gameplay.
   - Its audio is the most work: the FGM script engine plus a real MIDI synth with ADSR, vibrato and reverb, about 3k lines. The mupen64plus HLE alist is the DSP reference.
   - SFX alone (VADPCM plus the FGM ucd/tbl/LFO interpreter) is about 1.1k lines and could come first; BGM would follow.
5. Throughout, the per-game voice policy goes into the shared mixer as a strategy, not as forks of the mixer.

### 4.4 Open questions (probe before relying)
- Brawl: does the 0C0B voice-list pick draw sim `randi`? What do 0A01/0A05/0A07/0A09/0A0A mean exactly? Which My Music list does each stage use?
- Smash 4: the meaning of the TONE floats; the Marth `0x80280000` id form; how the hit SFX level/type maps to tones (commonsoundtable.csb?).
- Ultimate: the nus3bank TONE layout; the `end_point` vs header loop mismatch; the unnamed 8-char `.sqb` hash (probably "no voice"); `common.sqb`'s variant layout; sounds played from native status code.
- SSB64: the real AI rate (32,006 Hz computed) and end-to-end latency (by probe, if it ever matters at tier 2).

## 5. As built (2026-09-28): the shared layer and Melee

### 5.1 The shared layer (`engine/audio/`, headless; the app's side is `engine/frontend/app/audio.c`)

The plan of §4.1, with these choices:
- **Keys.** An event is keyed by (session tick, entity, per-entity seq): the session tick is
  `FsState.tick` before the step, monotonic over the session (the World's restarts every match).
  `FSessionPresent` (fsession.h) brackets each step's events and reports each snapshot load; it is
  context, so a session with or without sound steps to the same bytes (frontend_audio checks it).
- **Queue (`au_fx`, slosh fx.c).** Spawn on a new key, confirm on re-emission (no re-fire), cancel
  when the key's tick is resimulated without it, and finality from outside: `fx_finalize` with the
  newest tick no rollback can reach (netplay: the confirmed tick; local play: the latest). An
  instance stays cancellable for 24 ticks (more than the prediction cap). The events are the
  games' own kinds; a game adapter (`au_game.h`) says which it plays.
- **Stops apply once final.** A predicted stop ducks its sounds (a counted, 2 ms duck: they keep
  their place), a cancelled one un-ducks them, a final one releases them with the game's key-off.
  A stop only reaches sounds older than itself (by key), so a state change's stop never cuts the new
  state's first sound.
- **Mixer (`au_mix`).** Push model: the app tops one SDL3 stream up to ~50 ms per render frame; no
  callback thread. Voices over decoded PCM with linear resampling to 48 kHz, equal-power pan (and
  positional pan from the owner's screen x, which the app takes from the render's framing), pitch,
  buses (effects, voices, music) under the local volumes (F1: sound, master, effects, voices,
  music). Per-game plug-ins: a voice policy (limit, who gives way) and tickers (Melee's scripts run
  every 5 ms of output, at their exact place in the stream). One music stream from a pull decoder.
- **Codec (`au_dsp`).** DSP ADPCM, nibble-addressed (the AX's own addressing) and frame-streamed;
  shared with Brawl, Smash 4 (IDSP) and Ultimate later.
- **Assets.** Sound data is read through the import cache at `<root>/melee/sound/` (the .sem and
  .ssm files as the disc has them; ADPCM decoded when a sample first plays) and stays out of
  `MatchAssets` and its hash: a peer without it plays the same match in silence.

### 5.2 Melee

Sim side (`engine/games/melee/melee_sound.c`), events `MELEE_EV_SFX` (id after the game's remaps,
volume, pan, track, pitch, flags), `MELEE_EV_SFX_STOP` (a per-owner track mask) and `MELEE_EV_BGM`:
- the subaction commands 0x11 (the seven wrappers and six key-offs of ftAction_80071B50), 0x12
  (the smash voice), 0x26 (a random one of up to six), 0x27 (a sound object: pan by position or a
  sweep), 0x36/0x37 (footstep / landing: the floor's material picks the id, resolved by the
  presentation from main.dol's mpLib_803BF248); items' command 0x10;
- the hard-coded ones the traced scenarios reach: the hit sound (lbColl_80005BB0's table and its
  shared tracks; the "tink" on a hurtbox that doesn't take hits; the phantom hit's 85), for a
  fighter's hitbox and an item's; the clank; the damage sound and voice when hitlag ends
  (ftCo_80090718, decided at the launch); the jump's voice, the double jump's sound, the fast-fall,
  the grab, the shield's up/down/break; the KOs (the blast zone's sound, the two KO voices, the star
  KO's voice and twinkle, and the stop of every sound of the fighter's); Fox's and Falco's blaster
  (drawn, fired, put away);
- the stops of Fighter_ChangeMotionState (0x42, 0x4E and 0x2A without Ft_MF_KeepSfx), of the voice
  pair before each voice, and of the KOs;
- the random picks (0x12, 0x26, the damage voices, ft_PlaySFX's pitch roll, 0x27's direction, the
  sword clank, the alternate stage song) draw `rng_cosmetic` and emit the result
  (divergences.toml `melee.audio.rng`).
Presentation (`melee_audio.c`): the .sem script VM on the AX frame (waits, samples, volume, pan,
pitch, priority, loops, sleep, key-off; the script's pan wins at the first flush; level = script
volume x caller volume), the per-track cut (a new sample on a track keys off the last one),
the AX's 64 voices with the lowest priority giving way, the synth's key-off envelope, sound
objects, the footstep materials, and the stage music: grGroundParam's row for the stage (song,
alternate, rule, chance) and the song's .hps stream (block chain, loop, DSP ADPCM), started by the
event's roll.

Checked (`probes/dolphin` logs every sound play and stop at the driver's entry points,
probes/TRACE.md §2.5; `meleesim --sfx-out`; `tools/sfxdiff.py`), 25 scenarios re-recorded with
sound (the trace suite's inputs plus tests/melee/audio_ko.txt), play for play (same tick, id and
owner; a random pick by tick, owner and track):

| Scenarios | The game's fighter sounds | Matched |
|---|---|---|
| hits_jab, hits_usmash_150 (a smash, a hit, a voice, a KO), audio_ko (the star KO), hits_grab, hits_shield, hits_clank, hits_aerial, hits_lcancel, hits_roll, hits_shieldbreak, hits_tech, hits_techroll, hits_throw_back | 189 | 189 |
| fox_movement (walk, dash, jumps, fast-fall, landings), marth_movement, jumps_puff, ledge_quick (teeter, catch, climbs) | 118 | 118 |
| specials_fox_laser, specials_fox_shine, specials_falco_laser, specials_peach_n | 54 | 54 |
| specials_marth_s_ground | 34 | 33 |
| rebirth_wait | 8 | 7 |
| specials_falcon_n | 34 | 26 |
| specials_sheik_needles | 35 | 18 |
| **all** | **472** | **445** |

The 27 misses: Sheik's needle sounds (her special's code and the needle item's; 17), the
colour-animation scripts' sounds (the Falcon Punch victim's flash plays 145, 7 times: the engine
doesn't run colour animations), and the bottom blast zone's warning (96, 3 times: it needs the
stage camera's offsets, which the sim's stage doesn't carry yet). No extra plays anywhere; the
stops that cut a live sound (the voice track at a KO) fall on the game's ticks. Eight of the
matches are random picks (the smash voice, the damage voices), which draw another stream than the
game's by design. Not ours by design: the countdown's announcer (`if_*`) and the crowd (channels
5-6). Under `--rollback-fuzz 200` the sound events are byte-identical to a plain run's (a resim
re-emits every event with the same key and payload, the cosmetic picks included).

The mixed output against Dolphin's own (`run_probe.py --dump-audio`, `meleesim --wav-out`,
`tools/sfxwavcmp.py`): loudness envelopes (10 ms) correlate 0.76-0.86 over four scenarios
(audio_ko 0.81, fox_movement 0.76, specials_fox_laser 0.85, hits_usmash_150 0.86), ours 2-3 dB
louder where both sound (Dolphin's mix has the crowd, the announcer and reverb; ours is dry). The
gameplay traces are unchanged: 192/192 free and with `--feed hits`.

Not done: the hard-coded sounds no traced scenario reaches (most fighters' specials, items, the
respawn platform, other kind-specific ones), the three misses above, the crowd and announcer,
reverb, the giant/tiny/metal and Kirby remaps, the results screen's music. (The other games: §6.)

## 6. As built (2026-09-29): SSB64, Brawl, Smash 4, Ultimate

The app builds one adapter per game in the match (`AuSetup`, au_game.h); the stage's game plays the
music. Each game's sound emission is cosmetic only: every game's traces are byte-identical to before
(ssb64 62, brawl 38, sm4sh 39, ultimate 47 outputs `cmp`-equal), and under `--rollback-fuzz 200`
the sound events equal a plain run's (checked for SSB64 and Brawl). Levels are presentation choices
(each game's divergences.toml). Each simulator has `--sfx-out` / `--wav-out`; tests
`audio_<game>_*` (SKIP without the game's data).

| | SSB64 | Brawl | Smash 4 | Ultimate |
|---|---|---|---|---|
| **Sim events** | motion ops 14-20 (skipped in fast-forward), voice/loop/swing handles, loop stop on status change, smash voice from `rng_cosmetic`; hit, weapon hit, damage voice, shield on/off/break, down bounce, KO | the sfx thread in a cosmetic-only interpreter (`brawl_sound.c`); 0A00-0A0A, 0C0B/19/1D/1E/1F voice lists (`rng_cosmetic`), stop on subaction change, hit sound from the hitbox flags | `sound.bin` on script thread 3 (emit-only): Sound_Effect family, Transient, PLAY_SE_NO_3D, Low_Voice_Clip, PLAY_FLY_VOICE, stops; status-change stops; hit sound from SFXLevel/Type | `sound_*` on script thread 3 (emit-only): PLAY_SE*, PLAY_SEQUENCE, PLAY_STATUS, STOP_SE, SET_PLAY_INHIVIT, landing/step/down; status stops; hit sound from ATTACK's level/attr |
| **Data / codec** | B1_sounds2 ctl/tbl, VADPCM (`au_vadpcm`), fgm.ucd/tbl/unk: the FGM player (n_env.c) as a mixer ticker, 24 players / 16 voices | RSAR, RWSD 1.2, DSP ADPCM waves (`au_dsp`), per-player caps, 3D pan by x | nus3bank, soundlabeltable, soundseq (id `0x80000000 \| file << 16 \| seq`), IDSP (`au_idsp`) | nus3audio + tonelabel (hash40), .sqb, IDSP |
| **Music** | not built (S1_music.sbk sequencer) | the stage's My Music main song, BRSTM | bgm_mymusic/bgm_property pick, loose IDSP | ui_stage_db → ui_bgm_db → stream_property, Namco OPUS via libopus |
| **Checked against the game** | N64 probe FGM log (`SSB64_PROBE_SFX`): 313/313 plays and 23/23 stops on the game's tick (20 smash voices differ by design) | not (a Dolphin sfx probe isn't built) | not | not |

Open: the 0A op meanings, voice-list and hit-sound mappings for Brawl; nus3bank TONE parameters,
priority tables and PLAY_FLY_VOICE's choice for Smash 4/Ultimate; announcer, crowd, KO/shield/clank
sounds in the three later games; SSB64's music. The claims are in each game's claims.toml
(`*.audio.*`, `brawl.sound.*`).

### 6.1 As built (2026-09-30): costumes, forms, the audit, taunts

Reported: Pyra and Mythra silent, the male Wii Fit Trainer (Smash 4) with the female voice and her
smash attacks without voices, Zero Suit Samus's smashes (Brawl) missing sounds. What was wrong:

- **Ultimate's banks are per costume.** The archive has `sound/bank/fighter{,_voice}/{se,vc}_<name>_c<NN>`
  for every fighter, and for Pyra and Mythra nothing else (no `vc_eflame`, `se_eflame`): the adapter
  asked for the plain names, so both were silent; and the frontend listed only the slot's kind, so the
  other form's banks weren't loaded either. Now `AuSetup` lists each player's bodies and costume, the
  adapter loads `<bank>_c<NN>` (else the plain bank), and a sound plays from its owner's banks first
  (`AuSetup.who`: the entity's kind and its player's costume). Costumes that differ: the voices of Wii
  Fit Trainer, Robin, Corrin, Inkling, the Pokemon Trainer, Cloud, Bayonetta, Byleth, Ike alternate, the
  Koopalings each have their own, the Hero four (claim `ult.audio.costume-bank`).
- **Smash 4's costume banks** (`snd_vc_Wiifit_c01.nus3bank` and the like) share the bank's id (the
  Koopalings' have their own): both were loaded and the first answered, so every Wii Fit Trainer spoke
  with the female voice. A costume's bank now stands in for its fighter's by file name, for the costumes
  that take it (claim `sm4sh.audio.costume-bank`: odd costumes for Wii Fit Trainer, Robin, Corrin, Cloud;
  4-7 Bayonetta; 8-15 Little Mac; costume k the k-th Koopaling).
- **Smash 4's smash voices**: `PLAY_SEQUENCE_DAMAGESTOP` and `PLAY_DAMAGESTOP` weren't handled (her
  smashes' and many taunts' voices); now they play (the damage cut isn't reproduced). Bayonetta's
  forward smash and taunts branch on a costume-set test (`unk_5121D3C3`) that read false both ways: now
  set 0 (claim `sm4sh.audio.costume-test`).
- **Brawl's Zero Suit Samus**: her smash subactions' sfx threads play what they declare (the voice, the
  swing, the smash sounds, checked by `sndaudit`); the whip's own sounds (`snd_se_szerosuit_smash_S01-05`,
  `H01-05`) are named by no script: the whip article's code plays them, and the whip isn't simulated.
  Articles' subaction sfx threads (31 fighters have some, the whip none) now load and run on their owner
  (claim `brawl.sound.article-sfx`).
- **Layered entries** (both nus3 games): an entry or tone without audio is one the bank builds from others
  (Link's landings from his boots and gear, Marth's and Bayonetta's steps by the floor, Pyra's random
  voice groups). The first named part with audio stands in (claims `*.audio.layered-tones`; divergences
  `*.audio.layer-pick`).
- **Clanks**: Smash 4's `snd_se_common_Sousatu` and Ultimate's `se_common_offset` from ReboundStop (the
  game's code, not a script). Shields were already the scripts' (every game); Brawl's clank is its Rebound
  subaction's. The KO's blast sound of Brawl, Smash 4 and Ultimate wasn't found: still not played.

**Taunts** (a way to hear every fighter): SSB64's Appeal (already a status; D-pad up now gives the N64
pad's L), Melee's AppealS (the decomp's gate, the R/L pick, its IASA), Brawl's Appeal action (0x10C: its
own script picks the subaction by the D-pad slot; IC-Basic 8 is the facing), Smash 4 (0x14D) and Ultimate
(0x1D7) statuses on the D-pad's bits, the motion by the facing, to its end. Inputs: SSB64 and Melee D-pad
up; the others D-pad up / left or right / down (`SM_BTN_DL/DR` are new). Nana taunts after Popo (Melee's
queue, Brawl's and Ultimate's follow); a form or Luma doesn't. `frontend_taunts` checks one per game.

**The audit** (`sndaudit`, engine/frontend/tools; research/audio_audit.md): every offered fighter of every
game, each move from standing by the pad, the sound events against the sound commands of the motions it
reached, every event resolved through the game's adapter in the fighter's costume. Systematic causes it
found and that are fixed: the costume banks, the unhandled DAMAGESTOP plays, the layered entries (were
most of Ultimate's 837 moves with unresolved ids and Smash 4's 29), the costume-set test. `--wav DIR
[--reel]` renders runs offline.

Open: the KO sound in the three later games; the announcer and the crowd; SSB64's music; the nus3bank
layering (read, not guessed); the remaining audit rows (research/audio_audit.md).
