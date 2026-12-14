"""One startup selection for the entire run including the forced entry."""
from pathlib import Path
from scenes import scenes


def generate(gen, edit):
    scenes(gen, edit)
    opts = '''
extern unsigned assetOptions[16];
#define OPTIONS ((volatile unsigned*)(0x40000000 | (unsigned)assetOptions))
'''
    pcm = opts + Path('src/psp/audio_pcm.c').read_text()
    pcm = edit(pcm, 'static unsigned count;', '''static unsigned count;
unsigned assetOptions[16] __attribute__((aligned(64),section(".uncached")));
unsigned cap, options, chosen, startUs, allocUs, decodeUs, publishUs, bytes, entriesUsed;
unsigned poolHash = 2166136261u, idHash = 2166136261u;''')
    pcm = edit(pcm, '    if (count ||', '''    FILE* file = fopen("host0:/pcm-mode.txt","r");
    if (file) {
        fscanf(file,"%u %u",&cap,&options);
        fclose(file);
    }
    OPTIONS[0] = OPTIONS[1] = 0;
    OPTIONS[2] = options;
    startUs = sceKernelGetSystemTimeLow();
    if (count ||''')
    pcm = edit(pcm,'        tier = 1u', '        if (budgets[bit] > cap) continue;\n        tier = 1u')
    pcm = edit(pcm,'    if (bit < 0) return;', '''    allocUs = sceKernelGetSystemTimeLow()-startUs;
    if (bit < 0) return;
    chosen = budgets[bit];
    bytes = used;
    OPTIONS[0] = (unsigned)pool;
    OPTIONS[1] = (unsigned)pool+used;''')
    pcm = edit(pcm,'    sceKernelDcacheWritebackRange(pool,','''    decodeUs = sceKernelGetSystemTimeLow()-startUs-allocUs;
    sceKernelDcacheWritebackRange(pool,''')
    pcm = edit(pcm,'    count = i;', '''    count = i;
    publishUs = sceKernelGetSystemTimeLow()-startUs-allocUs-decodeUs;
    for (i = 0; i < count; ++i) {
        if (!samples[i]) continue;
        ++entriesUsed;
        idHash = (idHash ^ entries[i].offset)*16777619u;
    }
    for (i = 0; i < used/4; ++i) poolHash = (poolHash ^ ((unsigned*)pool)[i])*16777619u;''')
    (gen/'audio_pcm.c').write_text('#include <stdio.h>\n'+pcm)

    path = gen/'audio_mixer.c'
    src = edit(opts+path.read_text(), 'if (!(((uintptr_t)source_addr', 'if (!(OPTIONS[2]&1) && !(((uintptr_t)source_addr')
    src = edit(src, '        op[opcode].ticks += ticks;', '''        if (opcode == A_LOADBUFF && w1 >= OPTIONS[0] && w1 < OPTIONS[1]) {
            ++op[28].calls;
            op[28].ticks += ticks;
            op[28].work += ((w0>>16)&255)*16;
        }
        op[opcode].ticks += ticks;''')
    path.write_text(src)

    path = gen/'audio_synthesis.c'
    src = edit(path.read_text(),'static unsigned noteCount[4];','static unsigned noteCount[4], hits, misses;')
    src = edit(src,'    PACE_EVENT(41,','    PACE_EVENT(43, hits, misses, 0, 0, 0);\n    hits = misses = 0;\n    PACE_EVENT(41,')
    src = edit(src,'                if (pcm) {','''                if (pcm) ++hits;
                else if (bookSample->codec == CODEC_ADPCM) ++misses;
                if (pcm) {''')
    path.write_text(src)

    path = gen/'audio_me.c'
    src = 'static inline unsigned probe_count(void);\nextern unsigned chosen, options;\n'+path.read_text()
    src = edit(src,'        JOB[7] = 1;', '        JOB[7] = chosen;')
    src = edit(src,'        sBootResult == ME_CORE_T2_IMG_TABLE &&','        !(options&2) && sBootResult == ME_CORE_T2_IMG_TABLE &&')
    src = src.replace('int PspAudioMe_Boot(void) {','int PspAudioMe_Boot(void) {\n    if (options&8) return -1;')
    src = edit(src, 'end, count, failure, groups, voices, active, check;', 'end, count, failure, groups, voices, active, check, entered, hold;')
    src = edit(src, '        for (int lane = 0; lane < 4; ++lane)\n            scatter(BASE+', '''        env->entered = probe_count();
        for (int lane = 0; lane < 4; ++lane)
            scatter(BASE+''')
    src = edit(src, '    env->count = 0;\n    return 0;', '''    unsigned elapsed = probe_count()-env->entered;
    if (elapsed > env->hold) env->hold = elapsed;
    env->count = 0;
    return 0;''')
    src = edit(src, 'storage.groups = storage.voices = storage.active = 0;', 'storage.hold = storage.groups = storage.voices = storage.active = 0;')
    src = edit(src, 'JOB[12] = JOB[14] = 0;', 'JOB[12] = 0; JOB[14] = storage.hold;')
    path.write_text(src)

    path = gen/'renderer_bridge.c'
    src = edit(path.read_text(),'static unsigned peakHeap, bootTime, startTime;', '''static unsigned peakHeap, bootTime, startTime, transitions, modes;
extern unsigned cap, options, chosen, allocUs, decodeUs, publishUs, bytes, entriesUsed, poolHash, idHash;''')
    src = edit(src, '    if (!sPaceSaved && !(gGameFrameCount & 31))', '''    if ((options&4) && gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel) {
        static const int next[] = { PSP_AUDIO_OFF, PSP_AUDIO_SYNC, PSP_AUDIO_ASYNC, PSP_AUDIO_SYNC, PSP_AUDIO_ASYNC };
        modes |= 1u << PspAudioMode_GetActive();
        if (transitions < 5 && gGameFrameCount >= 60 + transitions*90)
            PspAudioMode_Request(next[transitions++]);
    }
    if (!sPaceSaved && !(gGameFrameCount & 31))''')
    src = edit(src, '    fprintf(file, "peak=', r'''    fprintf(file,"cap=%u\noptions=%u\ntier=%u\nallocation_us=%u\ndecode_us=%u\npublish_us=%u\nasset_bytes=%u\nentries=%u\nasset_hash=%08x\nid_hash=%08x\nswitches=%u\nmodes=%u\n",
            cap,options,chosen,allocUs,decodeUs,publishUs,bytes,entriesUsed,poolHash,idHash,transitions,modes);
    fprintf(file, "peak=''')
    path.write_text(src)

    path = gen/'audio_thread.c'
    path.write_text(edit(path.read_text(),
        '                result = PspAudioMixer_ExecuteCommandList(gAbiCmdBuffs[gAudioTaskIndexQ], abiCmdCount);',
        '''                unsigned start = sceKernelGetSystemTimeLow();
                result = PspAudioMixer_ExecuteCommandList(gAbiCmdBuffs[gAudioTaskIndexQ], abiCmdCount);
                PACE_EVENT(44, sceKernelGetSystemTimeLow()-start, result, abiCmdCount, 0, 0);'''))
    path = gen/'fox_game.c'
    src = edit(path.read_text(),'    if (fixtureLevel >= 0) {','''    extern unsigned options;
    static unsigned restoreFrame;
    if ((options&16) && gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_METEO &&
        gGameFrameCount == 300) {
        gNextGameState = GSTATE_PLAY;
        gNextLevel = LEVEL_BOLSE;
        AUDIO_SET_SPEC(SFX_LAYOUT_DEFAULT, AUDIOSPEC_BO);
        restoreFrame = gSysFrameCount+60;
    }
    if (restoreFrame && gSysFrameCount == restoreFrame) {
        Audio_SetVolume(AUDIO_TYPE_MUSIC, 99);
        Audio_SetVolume(AUDIO_TYPE_VOICE, 99);
        Audio_SetVolume(AUDIO_TYPE_SFX, 99);
        SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_BGM, 0, 127);
        SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_SFX, 0, 127);
        SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_VOICE, 0, 127);
    }
    if (fixtureLevel >= 0) {
        if (options&16) fixtureLevel = LEVEL_METEO;''')
    path.write_text(src)
