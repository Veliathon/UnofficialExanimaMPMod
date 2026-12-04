# ExanimaHealMod

Standalone heal mod for the Unofficial Exanima Multiplayer Mod (UEMM) fork.

## Use

1. Install UEMM as usual.
2. Start `Play UEMM + Heal.cmd` instead of `Exanima Co-op.exe`.
3. In game, press `F8`.

`Play UEMM + Heal.cmd` starts `heal_watcher.exe` first, waits for `exanima_coop.dll`, then injects `heal_spell.dll`. Start the watcher before Exanima; the launcher handles that.

By default, `F8` restores **0.05 red health** for **0.25 Focus**. The red bar maximum is **0.25** and full Focus is **1.0**, so four heals cost a full Focus bar and restore **0.20 red health** (80% of the red bar). The full 0.25 Focus is charged even when the last heal is clipped by the 0.25 red maximum.

A press is refused when:

- red health is at or below `dead_threshold` (you are dead);
- red health is already at `red_max` (full);
- Focus is below `focus_cost`;
- the `cooldown_ms` timer has not elapsed.

Refused presses cost no Focus and do not start the cooldown.

## Configuration

Edit `ExanimaHealMod\bin\config.json`. That is the copy beside `heal_spell.dll`; the DLL reads it once when it loads. Restart the game after changing it.

| Key | Default | Meaning |
| --- | --- | --- |
| `hotkey` | `"F8"` | Trigger key. Supports `F1`-`F24`, `Insert`, `Delete`, `Home`, `End`, `PageUp`, `PageDown`, or one character. Works only while the game is the foreground window. |
| `heal_amount` | `0.05` | Red health restored per accepted press. Clamped to `0.001`-`0.25`. |
| `focus_cost` | `0.25` | Focus spent per accepted press. Clamped to `0.0`-`1.0`. |
| `red_max` | `0.25` | Maximum red health used for the full check and the heal cap. Clamped to `0.01`-`0.25`. Keep the game's value. |
| `dead_threshold` | `0.005` | At or below this red health, healing is refused. Clamped to `0.0`-`0.05`. |
| `cooldown_ms` | `1000` | Minimum time between accepted heals, in milliseconds. Clamped to `0`-`60000`. |
| `probe_only` | `false` | If `true`, logs the values but does not change health or Focus. Use for testing. |
| `focus_cap` | `1.0` | Loaded but not used by the current build. |
| `allow_knocked_out` | `true` | Loaded but not used by the current build. |

The default ratio is **0.2 red health per 1.0 Focus** (`0.05 / 0.25`). To make healing cheaper or stronger, change `heal_amount` and `focus_cost`; the DLL applies the clamps above.

## Logs

- `%APPDATA%\ExanimaHealMod\watcher.log`
- `%APPDATA%\ExanimaHealMod\heal_spell.log`

## Build

Requires Windows x64, CMake 3.20+, Ninja, and Visual Studio with the C++ toolchain.

```bat
cmake -S ExanimaHealMod -B ExanimaHealMod/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ExanimaHealMod/build
```

The binaries use the static MSVC runtime. Output goes to `ExanimaHealMod/bin`.

## Compatibility

Verified against Exanima `V 0.9.5.2g` (Steam build `25803178`). The mod uses fixed memory offsets; a different game build may not work.
