# ace88 の使い方

[English](#english)

## ROM の配置

既定の探索先は `ace88.exe` の隣の `roms` です。`roms/FA`、`roms/MA`、`roms/pbios` も候補になります。複数の候補がある場合は起動時に選べます。初期設定は FA・V2・4 MHz・24 kHz・25 行・OPNA です。

| 形式 | 配置と起動 |
| --- | --- |
| 分割 ROM | 同じフォルダーに `n88.rom` と `disk.rom` または `n88sub.rom` を置きます。`disk.rom` が優先されます。 |
| 一体型 ROM | `roms` 直下に分割 ROM の必須ファイルがいずれもない場合、P88SR 互換の `PC88.rom`（`0x16000` または `0x1C000` バイト）を探索します。フォント・漢字 ROM は同じフォルダーに置けます。 |
| pbios | `--pbios-dir DIR` で明示的に選択します。自動探索で見つけた分割 ROM は、任意ファイルの有無やフォルダー名にかかわらず通常の分割 ROM として扱います。ドライブ 1 が空でもウィンドウを開きます。D88 を装着してリセットすると起動します。 |

分割 ROM の必須ファイルが片方だけある場合や、必須ファイルが不正な場合は起動エラーになります。欠落または不正な任意 ROM の領域は `FFh` を返します。BASIC の文字表示には、2 KiB の `font.rom` または第 1 水準漢字 ROM の字形を使います。

| 任意 ROM | 従来名 | QUASI88 名 |
| --- | --- | --- |
| N-BASIC 領域 | `n80.rom` | `n88n.rom` |
| 拡張 ROM 0～3 | `n88_0.rom`～`n88_3.rom` | `n88ext0.rom`～`n88ext3.rom` |
| 第 1・第 2 水準漢字 | `kanji1.rom`、`kanji2.rom` | `n88knj1.rom`、`n88knj2.rom` |
| MA 辞書 | `jisyo.rom` | `n88jisho.rom` |

## 操作

- **Disk > Drive 1 / Drive 2** で個別に D88 を開けます。ドライブ 1 に連結 D88 を開き、ドライブ 2 にファイルが設定されていなければ、2 枚目も自動で装着します。同じ収録ディスクを両ドライブへ同時に装着することはできません。
- **No Disk Selected** はファイルを開いたままドライブを空にし、**Release Disk Image** はファイルを解放します。**Save As** は元ファイルを保持し、変更を反映した連結全体を保存します。**New Blank Disk...** で作成したディスクは **Save** で保存できます。
- **End** または **System > Reset** でリセットします。ドライブ 1 が装着済みならディスク起動、空なら通常 ROM では ROM BASIC が起動します。pbios ではドライブ 1 が空だとメッセージを表示し、リセットを拒否します。装着状態と未保存の書き込みはリセットをまたいで保持されます。
- **System** でモード、クロック、音源を変更できます。設定を変更するとリセットします。
- **View > Fullscreen** で全画面に切り替えます。全画面で右クリックすると、ディスク操作、**Integer Scale**、**Fit to Screen**、**Exit Fullscreen** を使えます。**F12** は通常速度と全力駆動を切り替えます。

## 特殊キーの割り当て

| Windows のキー | PC-8801 側のキー |
| --- | --- |
| Pause（Pause/Break） | STOP |
| 左右の Alt | GRAPH |
| 左右の Ctrl | CTRL |
| Caps Lock（Windows が Caps Lock と同じ位置の「英数」として通知する場合を含む） | CAPS。押すたびにロック／解除 |
| F1～F10 | ゲストのファンクションキー |
| F11 | HELP |
| Print Screen | COPY |
| Page Up／Page Down | ROLL UP／ROLL DOWN |
| JIS のかなキー（SDL International 2） | かな |
| JIS の変換キー（SDL International 4） | 変換 |
| JIS の無変換キー（SDL International 5） | 決定 |

**End** は ace88 のリセット、**F12** は通常速度と全力駆動の切り替えです。入力は物理キーの位置に基づくため、キーボードの配列によってキーの刻印とゲストに入る文字が異なる場合があります。

## 起動オプションとリズム ROM

画面の表示言語は、起動時に `--lang ja`（日本語）、`--lang en`（英語）、`--lang auto`（既定）で選べます。自動では OS の優先言語から日本語または英語を選びます。対応する言語が見つからない場合は英語で表示します。コマンドラインのヘルプと診断は英語です。

```powershell
.\ace88.exe --model ma --rom-dir .\roms\MA --clock 8
.\ace88.exe --mode v1s --clock 4 --disk .\game.d88 --disk-boot
.\ace88.exe --pc88-rom .\roms\PC88.rom --font .\roms\font.rom
.\ace88.exe --help
```

`--disk FILE` は 1 枚目をドライブ 1 に、連結形式なら 2 枚目をドライブ 2 に装着します。`--disk-image N`、`--disk2 FILE`、`--disk2-image N` で上書きできます。`--rom-boot` と `--disk-boot` は初回起動に適用します。`--model ma` は内蔵拡張 RAM 128 KiB と任意の辞書 ROM を有効にし、8 KiB のサブ CPU ROM があれば 2HD を使えます。

OPNA リズム ROM は `roms/rhythm.rom` から読み込みます。別の場所は `--rhythm-rom FILE` で指定します。ROM がない場合も起動できます。手元の 16 bit PCM WAV を変換するには、未作成の出力パスの後に BD、SD、TOP、HH、TOM、RIM の順で渡します。

```powershell
.\ace88-rhythm-rom.exe .\roms\rhythm.rom bd.wav sd.wav top.wav hh.wav tom.wav rim.wav
```

## 対応範囲

FA／MA 相当の動作を基準とし、初代 PC-8801／mkII 固有の表示競合、PC-88VA、特殊周辺機器、セーブステートは対象外です。実機固有のタイミングや特殊なディスクの磁気記録には簡略化があります。

## English

### ROM layout

By default, ace88 searches `roms` next to `ace88.exe` and checks `roms/FA`, `roms/MA`, and `roms/pbios` for ROM sets. If several sets are available, choose one at startup. The initial settings are FA, V2, 4 MHz, 24 kHz, 25 rows, and OPNA.

| Format | Setup and boot |
| --- | --- |
| Split ROMs | Put `n88.rom` and either `disk.rom` or `n88sub.rom` in the same folder. `disk.rom` takes precedence. |
| Combined ROM | If neither required split ROM is present at the root of `roms`, ace88 checks there for a P88SR-compatible `PC88.rom` (`0x16000` or `0x1C000` bytes). Font and kanji ROMs can go in the same folder. |
| pbios | Select it explicitly with `--pbios-dir DIR`. Automatically discovered split ROM sets are treated as regular split ROMs regardless of optional files or the folder name. ace88 opens its window even when Drive 1 is empty. Mount a D88 in Drive 1 and reset to boot. |

Startup fails if only one of the two required split files is present or if a required file is invalid. Regions for missing or invalid optional ROMs read as `FFh`. BASIC uses glyphs from a 2 KiB `font.rom` or the level 1 kanji ROM.

| Optional ROM | Conventional name | QUASI88 name |
| --- | --- | --- |
| N-BASIC region | `n80.rom` | `n88n.rom` |
| Extensions 0–3 | `n88_0.rom`–`n88_3.rom` | `n88ext0.rom`–`n88ext3.rom` |
| Level 1 and 2 kanji | `kanji1.rom`, `kanji2.rom` | `n88knj1.rom`, `n88knj2.rom` |
| MA dictionary | `jisyo.rom` | `n88jisho.rom` |

### Controls

- **Disk > Drive 1 / Drive 2** opens a separate D88 for each drive. If you open a multi-image D88 in Drive 1 and Drive 2 has no assigned file, the second image mounts automatically in Drive 2. Each image can be mounted in only one drive at a time.
- **No Disk Selected** empties the drive while keeping the file open. **Release Disk Image** closes the file. **Save As** writes the entire container with your changes to a new file. Use **Save** for media created with **New Blank Disk...**.
- Press **End** or choose **System > Reset** to reset. A mounted disk in Drive 1 boots. With Drive 1 empty, standard ROMs boot ROM BASIC, while pbios displays a message and refuses the reset. Mounted disks and unsaved writes survive resets.
- Use **System** to select the mode, clock, and sound configuration. Changing a setting resets the emulator.
- Choose **View > Fullscreen** to enter fullscreen. Right-click there for disk actions, **Integer Scale**, **Fit to Screen**, and **Exit Fullscreen**. **F12** toggles normal and full speed.

### Special key mappings

| Windows key | PC-8801 key |
| --- | --- |
| Pause (Pause/Break) | STOP |
| Left or right Alt | GRAPH |
| Left or right Ctrl | CTRL |
| Caps Lock (including a Japanese Eisu notification from the Caps Lock position) | CAPS. Each press locks or unlocks it |
| F1–F10 | Guest function keys |
| F11 | HELP |
| Print Screen | COPY |
| Page Up / Page Down | ROLL UP / ROLL DOWN |
| JIS Kana key (SDL International 2) | Kana |
| JIS Henkan key (SDL International 4) | Conversion |
| JIS Muhenkan key (SDL International 5) | Confirm |

**End** resets ace88, and **F12** toggles normal and full speed. Input follows physical key positions, so the characters the guest receives may differ from the key labels on your keyboard layout.

### Startup options and the rhythm ROM

Choose the interface language at startup with `--lang ja` (Japanese), `--lang en` (English), or `--lang auto` (the default). Auto selects the first supported language from the operating system's preferences and falls back to English. Command-line help and diagnostics use English.

```powershell
.\ace88.exe --model ma --rom-dir .\roms\MA --clock 8
.\ace88.exe --mode v1s --clock 4 --disk .\game.d88 --disk-boot
.\ace88.exe --pc88-rom .\roms\PC88.rom --font .\roms\font.rom
.\ace88.exe --help
```

`--disk FILE` mounts image 1 in Drive 1 and, for a multi-image D88, image 2 in Drive 2. Use `--disk-image N`, `--disk2 FILE`, and `--disk2-image N` to override the selection. `--rom-boot` and `--disk-boot` apply to the initial boot. `--model ma` enables 128 KiB of expansion RAM and the optional dictionary ROM. A corresponding 8 KiB disk ROM enables 2HD support.

The default OPNA rhythm ROM is `roms/rhythm.rom`. Use `--rhythm-rom FILE` for another path. The emulator can start without it. To convert your own 16-bit PCM WAVs, give the tool an unused output path followed by BD, SD, TOP, HH, TOM, and RIM in that order.

```powershell
.\ace88-rhythm-rom.exe .\roms\rhythm.rom bd.wav sd.wav top.wav hh.wav tom.wav rim.wav
```

### Compatibility

The emulator targets FA and MA features. Display contention specific to the original PC-8801 and mkII, the PC-88VA, special peripherals, and save states are outside its scope. Some hardware timings and low-level disk recording details are approximated.
