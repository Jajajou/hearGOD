---
name: nghe-thu
description: Check hearGOD on the real app before saying that a change is done - numbers, CPU, a picture of the window, and a short listening list for the user. Use after every change to sound, devices, EQ, speed or the window, and to repeat a fault that the user reports.
---

# Nghe thử

Claude cannot hear. Numbers show that the maths is right. The user's ears decide if it sounds right.

`C=.agents/skills/nghe-thu/check.sh`

1. Tests: build and run them (commands in `AGENTS.md`).
2. Sound change: `$C probe hrtf/ari/dtf_nh1230.sofa eq/*.txt`. Compare with the numbers in `docs/PLAN.md`. It makes no sound.
3. Channel change: `$C layout` prints the speaker order that macOS reports. The engine, the left panel and the meter must all agree with it.
4. Speed change: `$C cpu` before and after, same music, same window size. Then again with the window hidden.
5. Window change: `$C shot`, then open the picture. Look at 1100x680 and at the smallest size, 720x480.
6. Listening list: tell the user at most three things to listen for, each with the track or test file and what is right and what is wrong.

## Rules

- The user may be listening now. Ask before you quit, restart or replace the running app, or change the system output.
- Only one hearGOD runs at a time, and every build uses the same settings file, `~/Library/Application Support/hearGOD.xml`. Copy that file before you start a new build.
- Never play a test signal at full level. Start at -40 dB. The user wears in-ear monitors.
- A fault that was reported: repeat it first and keep the number or the picture, then fix, then measure again.

## Report

What was measured, before and after, the picture, what the user must hear for themself, what is still wrong.
