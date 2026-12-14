"""Run scalar-output checks through loading and the entire fixture lead-in."""
from live import edit, gen

path = gen / "audio_me.c"
src = edit(path.read_text(), "static unsigned serial, windowJob;", """
static unsigned serial, windowJob, checked, groupsChecked, voicesChecked, longestHold;""")
src = edit(src, "        JOB[0] = JOB[7] == 2;", """
        if (gAguArm == 2 && gAguLimit && serial <= 16000) JOB[7] = 2;
        JOB[0] = JOB[7] == 2;""")
src = edit(src, "        PACE_EVENT(39,", """
        if (JOB[7] == 2 && !JOB[8]) {
            ++checked;
            groupsChecked += JOB[9];
            voicesChecked += JOB[10];
            if (JOB[14] > longestHold) longestHold = JOB[14];
        }
        PACE_EVENT(42, checked, groupsChecked, voicesChecked, longestHold, JOB[8]);
        PACE_EVENT(39,""")
path.write_text(src)
