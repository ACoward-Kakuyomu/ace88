# ビルドとリリース

[English](#english)

## Windows x64 のローカルビルド

Visual Studio 2026 の C++ デスクトップ開発ツールと Windows SDK、CMake 4.2 以上、PowerShell 7 を用意します。公開リポジトリのルートで実行してください。

実装は `src/core`、`src/frontend`、`src/tools` にあり、外部コードは `third_party`、回帰テストは `tests` にあります。

```powershell
$sdl = & ./.github/scripts/Get-Sdl.ps1 -Destination build/sdk
cmake --preset windows-x64-sdl "-DSDL3_DIR=$sdl"
cmake --build --preset windows-x64-sdl --config Release --parallel
ctest --preset windows-x64-sdl -C Release
```

SDL3 は [公式の 3.4.20 VC 開発パッケージ](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20) に固定しています。取得スクリプトは展開前に SHA-256 を検証します。ダウンロード済みなら `-Archive <ZIP のパス>` を渡せます。展開済みの SDK を使う場合は `SDL3_DIR` に同梱の `cmake` ディレクトリを指定します。

実行ファイルと SDL3 DLL は `build/windows-x64-sdl/Release` に生成されます。ROM と市販ディスクはビルドや CTest には不要です。SDL3 を使わずコアとリズム ROM 変換ツールをビルドする場合は、SDL3 の取得を省き、構成・ビルド・テストの各コマンドで `windows-x64` プリセットを使います。コア単体の configure には `SDL3_DIR` も不要です。

## 配布 ZIP と GitHub Actions

```powershell
& ./.github/scripts/New-ReleaseArchive.ps1 `
  -BuildDirectory build/windows-x64-sdl/Release -Destination out
```

生成するファイルは `ace88-<version>-windows-x64.zip` と `.zip.sha256` です。ZIP にはアプリ、リズム ROM 変換ツール、SDL3 DLL、資料とライセンスが入ります。起動 ROM、市販ディスク、WAV、テスト用の出力は配布対象外です。バージョンには実行ファイルの `ProductVersion` を使います。

バイナリ配布 ZIP の `third_party` には、chips と ymfm のライセンス文書をソースツリーと同じパスで収録します。

GitHub Actions の **Windows x64** はブランチへの push、プルリクエスト、手動実行で Release ビルドと CTest を実行し、ZIP と SHA-256 ファイルを保存します。公開するコミットをブランチに push し、CI の成功を待ってから、同じコミットに `vX.Y.Z` タグを付けて GitHub に push してください。タグのワークフローは、そのコミットの成功済みブランチ CI から ZIP と SHA-256 を取得し、照合して公開します。対象の成果物が取得できなければ公開は失敗します。タグは `CMakeLists.txt` の `project()` のバージョンと一致させてください。

公開時の本文には `.github/release-notes/vX.Y.Z.md` が使われます。そのタグのファイルがなければ `default.md` が使われます。

## English

### Build on Windows x64

Install the Visual Studio 2026 Desktop development with C++ tools, a Windows SDK, CMake 4.2 or later, and PowerShell 7. Run these commands at the root of the public repository.

Implementation code lives in `src/core`, `src/frontend`, and `src/tools`. Third-party code is in `third_party`, and regression tests are in `tests`.

```powershell
$sdl = & ./.github/scripts/Get-Sdl.ps1 -Destination build/sdk
cmake --preset windows-x64-sdl "-DSDL3_DIR=$sdl"
cmake --build --preset windows-x64-sdl --config Release --parallel
ctest --preset windows-x64-sdl -C Release
```

SDL3 is pinned to the [official 3.4.20 VC development package](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.20). The script verifies the SHA-256 before extraction. Pass `-Archive <path to ZIP>` to use an existing archive, or set `SDL3_DIR` to the SDK's `cmake` directory if it is already extracted.

The executables and SDL3 DLL are built in `build/windows-x64-sdl/Release`. Builds and CTest require no system ROMs or commercial disks. To build the core and rhythm ROM converter without SDL3, skip the SDK download and use the `windows-x64` preset for configure, build, and test. Omit `SDL3_DIR` when configuring that preset.

### Distribution ZIP and GitHub Actions

```powershell
& ./.github/scripts/New-ReleaseArchive.ps1 `
  -BuildDirectory build/windows-x64-sdl/Release -Destination out
```

This creates `ace88-<version>-windows-x64.zip` and its `.zip.sha256` file. The ZIP includes the application, the rhythm ROM converter, the SDL3 DLL, documentation, and licenses. Boot ROMs, commercial disks, WAVs, and test output are outside the distribution. The package version comes from the executable's `ProductVersion`.

The binary ZIP preserves the source-tree paths of the chips and ymfm license files under `third_party`.

The **Windows x64** GitHub Actions workflow builds Release, runs CTest, and stores the ZIP and SHA-256 file on branch pushes, pull requests, and manual runs. Push the release commit to a branch and wait for CI to pass. Then push a `vX.Y.Z` tag pointing to that same commit. The tag workflow downloads and verifies the assets from a successful branch CI run for that commit before publishing them. If the matching artifact is unavailable, publication fails. Use a tag that matches the version in `project()` in `CMakeLists.txt`.

The release uses `.github/release-notes/vX.Y.Z.md` as its description. If the tag has no matching file, the workflow uses `default.md`.
