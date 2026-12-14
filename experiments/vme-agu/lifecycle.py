"""Inject one clean exit after writeback and before the IDLE acknowledgement."""
from integrated import edit, gen

path = gen / 'audio_me.c'
src = edit(path.read_text(), '        JOB[0] = JOB[7] == 2;', '''
        JOB[0] = JOB[7] == 2;
        JOB[15] = gPaceActive && windowJob == 100;''')
src = edit(src, '            JOB[6] = probe_count() - JOB[5];', '''
            JOB[6] = probe_count() - JOB[5];
            if (JOB[15] && !storage.failure && !sMeResult)
                psp_audio_me_exit(PSP_AUDIO_ME_HALTED);''')
src = edit(src, '        PspAudioProfile_RecordFallback();', '''
        if (sMeExit == PSP_AUDIO_ME_HALTED && JOB[15]) {
            int boot = PspAudioMe_Boot();
            int init = PspAudioMe_Init();
            PACE_EVENT(43, sMeExit, boot, init, sMixerOnMe, sLastError);
            JOB[15] = 0;
        }
        PspAudioProfile_RecordFallback();''')
src = edit(src, '        if ((sLastError == 0) && !PspAudioMixer_ValidateState()) {', '''
        PACE_EVENT(44, commandCount, sLastError, sMixerOnMe, sPending, PspAudioMe_IsActive());
        if ((sLastError == 0) && !PspAudioMixer_ValidateState()) {''')
path.write_text(src)
path = gen / 'audio_thread.c'
path.write_text(edit(path.read_text(), '        if (sPendingOutputReserved) {\n            PspAudioOutput_Commit(sPendingOutput,', '''
        if (PspAudioMe_GetLastError() < 0) {
            unsigned bits = 0, j;
            for (j = 0; j < sPendingOutputSize; ++j) bits |= ((u8*)sPendingOutput)[j];
            PACE_EVENT(45, bits, sPendingOutputSize, sPendingOutputReserved, 0, 0);
        }
        if (sPendingOutputReserved) {
            PspAudioOutput_Commit(sPendingOutput,'''))
