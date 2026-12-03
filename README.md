# ace88

[English](#english)

ace88 は Windows 11 x64 向けの NEC PC-8801 シリーズエミュレーターです。PC-8801FA／MA 相当の機能を基礎に、主に SR 以降のソフトウェアを対象としています。

- V1S／V1H／V2、4／8 MHz、640×200／640×400 の表示
- D88 の 2 ドライブ、連結イメージの切り替え、ブランクディスク作成と別名保存。MA 設定では 2HD にも対応
- BEEP、OPN／OPNA、2 基の音源構成、外部 OPNA リズム ROM
- ウィンドウと全画面、End キーでリセット、F12 で全力駆動の切り替え

## はじめに

1. GitHub の **Releases** から `ace88-<version>-windows-x64.zip` を取得し、同じフォルダーに展開します。
2. `ace88.exe` の隣に `roms` を作り、用意した ROM を置きます。分割 ROM では `n88.rom` と `disk.rom`（または `n88sub.rom`）が必要です。ROM やソフトウェアのディスクイメージは別途用意してください。
3. `ace88.exe` を起動します。D88 から起動する場合は **Disk > Drive 1 > Select Disk Image...** で装着し、**End** または **System > Reset** を実行します。

純正 FA で ROM BASIC を使う場合は、拡張 ROM `n88_0.rom`～`n88_3.rom`（または `n88ext0.rom`～`n88ext3.rom`）も同じフォルダーに置いてください。文字表示には、2 KiB の `font.rom` または第 1 水準漢字 ROM（`kanji1.rom` または `n88knj1.rom`）を使います。pbios を使う場合は PowerShell で `.\ace88.exe --pbios-dir .\roms\pbios` のように起動します。

Visual C++ ランタイムが必要です。未導入の場合は [Microsoft Visual C++ 再頒布可能パッケージ（x64）](https://learn.microsoft.com/ja-jp/cpp/windows/latest-supported-vc-redist/) をインストールしてください。

- [使い方・ROM 配置・特殊キー](docs/USAGE.md)
- [ビルド・テスト・GitHub Releases](docs/BUILD.md)
- [MIT ライセンス](LICENSE)と[第三者ソフトウェア](THIRD_PARTY_NOTICES.md)

## English

ace88 is an NEC PC-8801 series emulator for Windows 11 x64. It models features of the PC-8801FA and MA and primarily targets software for the SR and later models.

- V1S, V1H, and V2 modes, 4 and 8 MHz clocks, and 640×200 and 640×400 display modes
- Two D88 drives, multi-image selection, blank disk creation, and Save As. The MA configuration also supports 2HD media
- BEEP, OPN and OPNA, dual sound configurations, and external OPNA rhythm ROMs
- Windowed and fullscreen display, End to reset, and F12 to toggle full speed

### Getting started

1. Download `ace88-<version>-windows-x64.zip` from **Releases** on GitHub and extract its contents together.
2. Create a `roms` folder next to `ace88.exe` and add your ROM files. A split ROM set requires `n88.rom` and `disk.rom` (or `n88sub.rom`). Supply your own ROMs and software disk images.
3. Launch `ace88.exe`. To boot from a D88, mount it using **Disk > Drive 1 > Select Disk Image...**, then press **End** or choose **System > Reset**.

To run ROM BASIC with original FA ROMs, place the extension ROMs `n88_0.rom`–`n88_3.rom` (or `n88ext0.rom`–`n88ext3.rom`) in the same folder. For text glyphs, supply a 2 KiB `font.rom` or a level 1 kanji ROM (`kanji1.rom` or `n88knj1.rom`). To use pbios, launch it explicitly from PowerShell, for example with `.\ace88.exe --pbios-dir .\roms\pbios`.

The application requires the Visual C++ runtime. If needed, install the [Microsoft Visual C++ Redistributable for x64](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist/).

- [Usage, ROM layout, and special keys](docs/USAGE.md#english)
- [Build, test, and GitHub Releases](docs/BUILD.md#english)
- [MIT license](LICENSE) and [third-party software](THIRD_PARTY_NOTICES.md#english)
