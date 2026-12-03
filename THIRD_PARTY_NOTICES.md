# 第三者ソフトウェア

[English](#english)

- **Z80 のレジスタ処理と 8 ビット ALU** は **acesms** から移植し、ace88 の一部として MIT ライセンスで配布しています。 [取り込み元 `f1e39b3`](https://github.com/ACoward-Kakuyomu/acesms/commit/f1e39b372aaf36dffdc7da69768137059a332795)
- **Z80 の T-state デコーダー** は **floooh/chips** 由来です。acesms 由来のレジスタ処理と ALU を呼び出すように改変しています。 [取り込み元 `7ef8776`](https://github.com/floooh/chips/commit/7ef8776f637a6424ac615da64de6b968b06de791) · [著作権表示と zlib/libpng ライセンス](third_party/chips/LICENSE)
- **ymfm** の YM2203／YM2608 実装は [上流コミット `81aec25`](https://github.com/aaronsgiles/ymfm/commit/81aec25ccbb98f4873a255f7551ac4dadac59b4a) から取り込んでいます。[BSD 3-Clause ライセンス](third_party/ymfm/LICENSE) を同梱しています。
- **SDL3 3.4.20** は [公式 VC パッケージ](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20) の DLL を使います。バイナリ配布には zlib ライセンスの `SDL3-LICENSE.txt` を同梱します。

## English

- The **Z80 register handling and 8-bit ALU** are adapted from **acesms** and distributed as part of ace88 under the MIT License. [Source commit `f1e39b3`](https://github.com/ACoward-Kakuyomu/acesms/commit/f1e39b372aaf36dffdc7da69768137059a332795)
- **The Z80 T-state decoder** comes from **floooh/chips** and is modified to call the acesms-derived register and ALU code. [Source commit `7ef8776`](https://github.com/floooh/chips/commit/7ef8776f637a6424ac615da64de6b968b06de791) · [Copyright and zlib/libpng license](third_party/chips/LICENSE)
- **ymfm** provides the YM2203 and YM2608 implementations from [upstream commit `81aec25`](https://github.com/aaronsgiles/ymfm/commit/81aec25ccbb98f4873a255f7551ac4dadac59b4a). The [BSD 3-Clause license](third_party/ymfm/LICENSE) is included.
- **SDL3 3.4.20** uses the DLL from the [official VC package](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20). Binary distributions include its zlib license as `SDL3-LICENSE.txt`.
