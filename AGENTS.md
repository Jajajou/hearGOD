# hearGOD - agent instructions

For every coding agent (Claude Code, Freebuff). All rules are in this file: Freebuff does not read `CLAUDE.md`.

macOS app (Apple Silicon). Takes up to 16 channels from BlackHole 16ch, places each one in space with an HRIR (how a sound from one direction reaches each ear), adds a headphone EQ and plays stereo.
Stack: C++20, JUCE 8 (window, devices), Accelerate/vDSP (maths), libmysofa (SOFA files), PortAudio (command line version), GoogleTest.

## How to work with the user

- Speak Vietnamese, short sentences, plain words. Explain a sound term once in plain words.
- Before work that takes more than one PR or can be read in two ways: say back in 3 lines what the user wants and what is in the way. Then go on; wait only for an answer that is theirs to give.
- The same correction twice: make it a test or a script. A line of text only when that is not possible.
- "Done" comes with proof: test output, a number before and after, or a picture. Use skill `nghe-thu`.
- One piece of work, one chat. "Bàn giao" and "làm tiếp": skill `ban-giao`. After "làm tiếp" say the plan and end the turn with a question; change nothing before the user says yes.
- The list of work, with the reasons and the numbers, is `docs/PLAN.md`. Mark a ticket there when it is merged.

Ask first:
- Quit, restart or replace the hearGOD that is running, or change the system output. The user may be listening.
- Push, open or merge a PR, make a GitHub issue, tag a release. The repo is public.
- Delete or overwrite the user's files, force push, history rewrite.
- How it should sound or look, when there is more than one good answer.

## Hard rules
1. **Protect the ears.** Input and output are never the same device. No test signal at full level. A change to gain, EQ or devices needs a test that the output stays finite and at or below 0 dBFS.
2. **Audio thread** (`audioDeviceIOCallbackWithContext`, `paCallback`, and all that they call): no memory allocation or release, no lock that waits, no file, no log. That includes the last `shared_ptr` to an engine.
3. One table for speakers: channel order, names and angles come from one place. The engine, the panel, the meter and head tracking read it.
4. The build uses `-ffast-math`. `std::isnan` and `std::isfinite` do not work there. Check the bits, or compile that file without the flag.
5. The repo is public. No `*.sofa` file, no measurement from others without a licence, no personal path.
6. No new dependency without asking. Keep diffs small. Do not refactor outside the ticket.

## Git
- Branch from `develop`: `feat/HG-<n>`, `fix/HG-<n>`, `docs/HG-<n>`. `<n>` is the GitHub issue number.
- Commit: `type HG-<n>: short description` (feat, fix, refactor, docs, test, chore, perf, ci).
- PR to `develop`, never to `main`. One ticket, one branch, one PR, squash merge.
- `CLAUDE.md` and `.claude/` are in the global gitignore of this Mac. Add them with `git add -f`. Skills live in `.agents/skills/`; `.claude/skills` is a link to it.

## Test first
Failing test (RED), smallest code that passes (GREEN), then clean up. Never weaken a test to make it pass.

## Heavy work takes turns
Other projects and agents use this Mac too. Builds, `ctest` with a build, and measuring go through the queue: `~/.local/bin/xep-hang <command>`. It waits for its turn, then runs. `xep-hang` alone shows who runs and who waits.
- Measuring speed: `xep-hang --mot-minh <command>` also waits until the machine is quiet. `check.sh paint` does that by itself.
- At most `--parallel 4`: each compiler takes up to 0.9 GB and the Mac has 16.
- Waiting is normal. Do not kill the job of another project and do not go around the queue. On another machine without `xep-hang` run the command directly.

## Checks before every PR
```bash
./scripts/ci.sh
```
Or manually:
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
xep-hang cmake --build build --parallel 4 --target hearGOD_tests hearGOD_app hearGOD
./build/hearGOD_tests
```
Then skill `nghe-thu`. Leave `build_juce/` alone: the user runs the app from there.
CI/CD runs locally via `scripts/ci.sh` and `scripts/release.sh` (GitHub Actions is disabled).

## Docs (part of done)
`README.md` when behaviour changes, `docs/PLAN.md` when a ticket is done.

## Map
- `src/core/` sound maths: `fdl` (one convolution), `nuols_engine` (all channels), `dfe_compensator`, `tracking_controller`.
- `src/eq/` EQ file reader and filters. `src/io/` SOFA files, head tracking over UDP.
- `src/gui/` the app. `HearGodAudioProcessor` is the audio callback. `MainComponent_*.cpp` is one class in six files.
- `src/main.cpp`, `src/audio/` command line version. It uses the same core.
- `include/hearGOD/types.h` channels and speaker angles.
