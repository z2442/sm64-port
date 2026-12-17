# PSP版 スーパーマリオ64

🌐 [English](README.md) · [Español](README.es.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · **日本語**

**スーパーマリオ64** を **Sony PSP** 向けにネイティブ移植したものです。**US版・日本版(JP)・ヨーロッパ版(EU)・Shindou版(SH)** に対応し、
[sm64-port](https://github.com/sm64-port/sm64-port) / [n64decomp/sm64](https://github.com/n64decomp/sm64) の逆コンパイル、
および [z2442](https://github.com/z2442/sm64-port) のPSP移植をベースにしています。

> この文書は[英語版README](README.md)の翻訳です。内容に差異がある場合は英語版が優先されます。非常に技術的な部分(実験的なTV出力、開発者向け情報)は英語版に詳しく書かれており、ここでは要約しています。
> 翻訳はネイティブスピーカーによる確認を受けていません。修正のご提案を歓迎します。

**この移植でできること**

- **30 / 60 FPS** の切り替え、フレームペーシングの設定。
- サウンドはPSPの **Media Engine**(2つ目のCPU)で生成され、メインCPUをゲームに回せます。
- ポーズ画面から開ける **ゲーム内オプションメニュー**(設定をいくつかのセクションにまとめたもの:System Settings、Game Settings、Controls。各項目に短い説明付き)。
- 設定はすべて、手で編集もできる **テキストファイル** `sm64config.txt` に保存されます。
- セーブデータは通常のPSPゲームと同様にメモリースティックに保存されます。
- **同じコードから4つのバージョン**:US、JP、EU(英語・フランス語・ドイツ語、PSPの16:9画面に合わせたPALレイアウト)、Shindou。[対応バージョン](#対応バージョン)を参照してください。
- **2人用のWLANマルチプレイ**(PSPのアドホック通信、ルーターやインターネットは不要)。sm64coopdx風で、マリオ、ルイージ、青キノピオ、黄キノピオ、ワルイージ、ワリオが使えます。[マルチプレイ(WLAN)](#マルチプレイwlan)を参照してください。
- **ひとりでルイージを使う**:セーブデータを選ぶときに **L + R** を押したままにします(New スーパーマリオブラザーズ DSと同じ)。タイトル画面に戻るとマリオに戻ります。

> **このリポジトリにはゲームデータは含まれていません。** ビルド時にPSP用へ変換するため、
> 使用するバージョンの **スーパーマリオ64のROMをご自身でご用意ください**。ROMは含まれておらず、配布もしていません。
> 本プロジェクトはファンによるもので、任天堂とは一切関係ありません。

---

## 目次

1. [必要なもの](#1-必要なもの)
2. [Windowsでビルドする(手順)](#2-windowsでビルドする手順)
3. [PSPにインストールする(またはPPSSPPで開く)](#3-pspにインストールするまたはppssppで開く)
4. [遊ぶ:操作・オプションメニュー・セーブ](#4-遊ぶ操作オプションメニューセーブ)
5. [トラブルシューティング](#5-トラブルシューティング)
6. [Linux / WSLでビルドする](#6-linux--wslでビルドする)
7. [開発者向け](#7-開発者向け)
8. [クレジット](#8-クレジット)

---

## 1. 必要なもの

| 項目 | 詳細 |
|---|---|
| **PC** | Windows 10 または 11(64ビット)、空き容量 約 **10 GB**、インターネット接続(初回ビルド時のみ)。 |
| **スーパーマリオ64のROM** | ビルドしたいバージョンの **`.z64`** 形式(8 MB、ビッグエンディアン)。正確なファイル名とSHA-1は下の表を参照。 |
| **Docker Desktop** | 個人利用は無料。PSP用コンパイラ一式が入っているため、開発ツールのインストールは不要です。 |
| **カスタムファームウェア入りのPSP** | ARK-4、PRO CFWなど、およびメモリースティック。*または*エミュレータ [PPSSPP](https://www.ppsspp.org/)。 |

PCにインストールするのはDocker Desktopだけです。それ以外(コンパイラ、Python、ライブラリ)は、ビルドスクリプトが作るDockerコンテナ内にあります。

**PSP-1000(RAM 24 MB):** このゲームはすべての機種で通常の24 MBのメモリだけを使うため、PSP-1000でもPSP-2000 / 3000と同じメモリで動作します。PSP-1000に設定したPPSSPPで起動・動作します(2人マルチプレイも確認済み)が、**実機のPSP-1000ではまだテストしていません**。TV出力はPSP-1000では使えません。

### 対応バージョン

| バージョン | 用意するファイル | ROMのSHA-1 | 状態 |
|---|---|---|---|
| **US**(北米) | `baserom.us.z64` | `9bef1128717f958171a4afac3ed78ee2bb4e86ce` | メインのバージョン。最もテストされています。 |
| **JP**(日本) | `baserom.jp.z64` | `8a20a5c83d6ceb0f0506cfc9fa20d8f438cafe51` | ビルド可能。テストは少なめ。 |
| **EU**(ヨーロッパ) | `baserom.eu.z64` | `4ac5721683d0e0b6bbb561b58a71740845dceea9` | 英語・フランス語・ドイツ語。PSP実機とPPSSPPでテスト済み。 |
| **SH**(Shindou、日本 1997) | `baserom.sh.z64` | `3f319ae697533a255a1003d09202379d78d5a2e0` | サウンドを含めすべてSH ROM由来で、Shindouのサウンドエンジンで再生します。 |

各ビルドは独立したゲームです。ビルドしたバージョンがそのまま得られます。ROMのファイル名は表のとおり(すべて小文字)にしてください。

**既知の制限**

- Shindou版では振動(Rumble)は使えません(PSPには振動モーターがありません)。
- 全バージョンが同じ保存フォルダとファイル名(`PSP\SAVEDATA\SM64PORT\sm64_save_file.bin`)を使います。バージョン間のセーブ互換は保証されません。**別バージョンに切り替える前にこのファイルをバックアップしてください。**

---

## 2. Windowsでビルドする(手順)

### ステップ1 — ROMを確認する

(例はUS版です。他のバージョンは[表](#対応バージョン)のSHA-1と比較してください。)

1. Windowsで **拡張子を表示** します:エクスプローラーの **表示 → 表示 → ファイル名拡張子**。
   (非表示のままだと、`baserom.us.z64` に改名したつもりが `baserom.us.z64.z64` になり、ビルドで見つかりません。)
2. スタートボタンを右クリック → **ターミナル**(または **Windows PowerShell**)で、ROMのパスを指定して実行します:

   ```powershell
   Get-FileHash -Algorithm SHA1 "C:\ROMのパス\rom.z64"
   ```

3. 結果が `9BEF1128717F958171A4AFAC3ED78EE2BB4E86CE`(US)と完全に一致する必要があります。
   異なる場合は、別バージョンのROMか別形式(`.v64` / `.n64`)です。ビルドには `.z64` 形式が必要です。

### ステップ2 — Docker Desktopをインストールする

1. <https://www.docker.com/products/docker-desktop/> からダウンロードしてインストーラーを実行します。
   **「Use WSL 2 instead of Hyper-V」** は有効のままにします(既定)。
2. インストーラーに求められたらPCを再起動します。
3. スタートメニューから **Docker Desktop** を開き、利用規約に同意します。左下に
   **「Engine running」**(緑)と表示されるまで待ちます。**ビルド中は常にDocker Desktopを開いておく必要があります。**
4. 確認のため、PowerShellで次を実行します:

   ```powershell
   docker --version
   ```

   `Docker version 27.x.x` のように表示されるはずです。

> Dockerが **仮想化** について警告する場合は、PCのBIOS/UEFIで有効にしてください
> (「Intel VT-x」「SVM Mode」「Virtualization Technology」などを探します)。[トラブルシューティング](#5-トラブルシューティング)も参照。

### ステップ3 — プロジェクトをダウンロードする

追加ソフト不要の最も簡単な方法:

1. このリポジトリのページで緑の **Code** ボタン → **Download ZIP** をクリックします。
2. ZIPを、**短く、スペースや日本語を含まないフォルダ**(例:`C:\sm64-psp`)に展開します。
   長すぎるパスや、OneDriveで同期されるフォルダは避けてください。

*(すでにGitを使っている場合は `git clone https://github.com/z2442/sm64-port.git` でも構いません。)*

### ステップ4 — ROMをプロジェクトフォルダに置く

1. ROMをプロジェクトフォルダの **`Makefile` と同じ場所** にコピーします。
2. 名前を正確に **`baserom.<version>.z64`**(すべて小文字)に変更します。`<version>` は `us`、`jp`、`eu`、`sh` のいずれかです(例:`baserom.us.z64`)。

フォルダには `Makefile`、`build_psp.ps1`、`Dockerfile.psp`、`src`、そしてROM(例:`baserom.us.z64`)などがあるはずです。

### ステップ5 — ビルドスクリプトを実行する

1. エクスプローラーでプロジェクトフォルダを開き、アドレスバーの空いた部分をクリックして `powershell` と入力し **Enter** を押します。
   (フォルダ内でPowerShellが開きます。Windows 11では、空白部分を右クリック → **ターミナルで開く** でも可。)
2. 次を実行します:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\build_psp.ps1
   ```

   これは **US** 版をビルドします。他のバージョンは `-Version` を付けます:

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\build_psp.ps1 -Version eu
   ```

   (`us`、`jp`、`eu`、`sh`。)`-ExecutionPolicy Bypass` は設定を変えずに、今回だけスクリプトの実行を許可します。

3. 待ちます。**初回** は次の3つが行われ、時間がかかります:
   1. PSP用コンパイラのダウンロードと、`sm64psp` という小さなDockerイメージの作成(数分、ネット接続が必要)。
   2. ROMからの画像・音声の抽出。
   3. ゲームのコンパイル(最も長い部分。画面が文字で埋まりますが正常です)。
4. 最後に次のように表示されます:

   ```
   Listo: build\us_psp\mario64\  (copia EBOOT.PBP y SM64.PRX juntos a la misma carpeta de la PSP)
   ```

   (メッセージはスペイン語です。フォルダ名はバージョンにより `build\eu_psp\mario64\`、`build\jp_psp\mario64\`、`build\sh_psp\mario64\` になります。)

   2回目以降はずっと速くなります。変更した部分だけが再コンパイルされます。

**スクリプトのオプション**

| コマンド | 効果 |
|---|---|
| `.\build_psp.ps1 -Version eu` | バージョンを選択:`us`(既定)、`jp`、`eu`、`sh`。 |
| `.\build_psp.ps1 -Clean` | そのバージョンの前回のビルドを先に削除します。おかしくなった時に使います。 |
| `.\build_psp.ps1 -Opt O2` | `-O3` の代わりに `-O2` でビルド(別フォルダ `build_O2\`)。 |
| `.\build_psp.ps1 -Rebuild` | Dockerイメージを作り直します(`Dockerfile.psp` を変更した時のみ)。 |

(`powershell -ExecutionPolicy Bypass -File` を先頭に付けるのを忘れずに。例:
`powershell -ExecutionPolicy Bypass -File .\build_psp.ps1 -Version eu -Clean`)

### ステップ6 — 成果物を見つける

ゲームは **`build\<version>_psp\mario64\`**(例:`build\us_psp\mario64\`)にある **`EBOOT.PBP`** と **`SM64.PRX`** の2ファイルです。常に同じフォルダに一緒に置いてください。`EBOOT.PBP` は小さなローダーで、`SM64.PRX` がゲーム本体です(これにより実機での起動が大幅に速くなります)。

---

## 3. PSPにインストールする(またはPPSSPPで開く)

### 実機のPSP

1. PSPをUSBケーブルでPCにつなぎ、XMBで **USB接続** を有効にします。または、メモリースティックを取り出してカードリーダーに挿します。
2. メモリースティックの **`PSP`** フォルダ → **`GAME`** を開きます。
3. 新しいフォルダ **`SM64`**(複数バージョンなら別名、例:`SM64_EU`)を作り、`EBOOT.PBP` と `SM64.PRX` の **両方** をコピーします。パスは次のとおりです:

   ```
   PSP\GAME\SM64\EBOOT.PBP
   PSP\GAME\SM64\SM64.PRX
   ```

4. PSPを取り外します。XMBの **ゲーム → メモリースティック** に **Super Mario 64** が表示されます。

> ホームブリューを実行するには **カスタムファームウェア**(ARK-4、PRO、MEなど)が必要です。この移植は **ARK-4・333 MHz** のPSPで開発・テストしました。
> **PSP go** の場合は、本体メモリの `PSP\GAME` フォルダにコピーしてください。
> **PSP goの「ゲームを一時停止」(実験的):** このゲームは通常の24MBのメモリだけを使う(PSP-1000と同じ)ため、goが一時停止中のゲームを保存する追加メモリは空いたままで、goの「ゲームを一時停止」(PSボタン)を使えます。実機のPSP goではまだテストしていません。

### PCなしでリリースからインストールする

お使いのバージョンのリリースが公開されていれば(GitHub → *Releases*)、ビルドもDockerも不要です。リリースにはゲームデータは含まれず、初回起動時に **ご自身のROM** から自動的に準備されます。

1. バージョンに合ったzip(`SM64-PSP-us.zip`、`-jp`、`-eu`、`-sh`)をダウンロードして展開し、**`PSP`** フォルダをメモリースティックのルートにコピーします(確認が出たらマージ)。
2. ご自身のROMを `PSP\GAME\SM64_<VERSION>\data\` に置きます(ファイル名は自由、`.z64`・`.v64`・`.n64` 可)。
3. XMBから **Super Mario 64** を起動します。初回はROMを確認してゲームを組み立てます(進行バーが表示され、時間がかかることがあります)。完了後にゲームが始まります。次回からは直接起動し、ROM・`SM64.template.prx`・`manifest.bin` は不要になり削除できます。

インストーラーはPSPの言語(英語・フランス語・ドイツ語・スペイン語・イタリア語・日本語)でメッセージを表示します。ROMが見つからないと表示される場合は、そのバージョンの元の8 MBのROMか確認してください(SHA-1は[上の表](#対応バージョン))。インストーラーは実機のPSP-3000でテスト済みです。他の機種(特にPSP-1000)での結果報告を歓迎します。

### オプション:TV出力(実験的)

PSPのビデオケーブル経由でテレビに映像を出力できます。**PSP-2000 / 3000** のみ対応です(TV出力のないPSP-1000とPSP Street(E1000)では無効です。**PSP Go** は独自のTV出力を持っていますが、実機でテストできていないため、現時点では無効にしています)。**`SM64.PRX` に組み込み済み** の小さな補助モジュールを使います(追加コピーは不要)。**Options → System Settings → TV Output**(ポーズ中、またはファイル選択画面で **SELECT**。ケーブルが検出されないとページ全体がグレーになり変更できません。TVの設定値は保存されたままです)で **TV Output** を **240p**、**480i**、**480p** から選びます(**480p** は *コンポーネント* ケーブルが必要。**240p** と **480i** はコンポジット/AVケーブルでも可)。この機能は **実験的** です。実機のPSP-3000でコンポーネントケーブルとコンポジット/AVケーブルの両方でテスト済みですが、**480pは未テスト**(使用したテレビが非対応)です。画面が真っ黒のままなら、ゲームを再起動してください。TVが約5秒もたなかった場合は、次回起動時に自動的にTV Outputが *Off* に戻ります。詳細(表示領域、オーバースキャン、縦位置、制限、ケーブル接続時の音声、HOMEボタン)は[英語版README](README.md#optional-tv-output-experimental)を参照してください。

### PPSSPP(PC / Android)

PPSSPPを開き、**Load…** で `EBOOT.PBP` を選びます(`SM64.PRX` は同じフォルダに置いたまま)。またはファイルをPPSSPPのウィンドウにドラッグします。

---

## 4. 遊ぶ:操作・オプションメニュー・セーブ

### 既定の操作

| PSP | 機能 |
|---|---|
| **アナログスティック** | マリオの移動 |
| **✕ バツ** | A(ジャンプ) |
| **□ 四角** | B(パンチ / ダイブ) |
| **○ 丸** または **L** | Z(しゃがみ / ヒップドロップ) |
| **R** | R(カメラモード) |
| **△ 三角** | N64の「L」ボタン(ゲームでは未使用) |
| **方向キー** | Cボタン(カメラ。上 = 一人称視点) |
| **START** | ポーズ |

すべてオプションメニューで変更できます。

### オプションメニュー

1. **START** を押してゲームを一時停止します。
2. **R** を押します(ポーズ画面の右下に「**R: Options**」と表示されます)。

ファイル選択画面では **SELECT** で同じメニューが開きます。

| ボタン | 動作 |
|---|---|
| 方向キー / スティック **上下** | 項目の移動 |
| 方向キー **左右** または **A** | 値の変更 / ページを開く |
| **B** | 戻る |
| **L** / **R** | 同じセクションの前 / 次のページ |
| **START**(ポーズの最初のリストでは **R**、ファイル選択画面では **SELECT** も) | メニューを閉じる(すべて保存) |

A、B、R、STARTはゲームのボタンです。メニューは操作設定に従います(初期設定ではAが **✕**、Bが **□**)。

**ページ**

最初の画面は短いリストです:**System Settings**、**Game Settings**、**Controls**、**Multiplayer**(ファイル選択画面では常に表示、WLANオフならグレー。ポーズ中は部屋の中のみ)、ポーズ中は **Exit to Title**。**A** で選ぶと開き、その中では **L** / **R** でページを切り替え(最初と最後のページで止まります)、**B** でリストに戻ります。下の枠に選択中の項目の説明が表示されます。各ページの最後にそのページ用の *Reset to Defaults* があります。

- **System Settings** — 2ページ:
  - **Audio** — Music Volume と Effects Volume(0〜100、100がゲーム本来の音量)、Sound Mode(Stereo、Mono、Headset)、Show Sound CPU。Sound Modeはファイル選択画面と同じ設定です(セーブデータに保存され、どちらで変更しても両方に反映されます)。
  - **TV Output** — ビデオケーブルが必要(PSP-2000 / 3000)。ケーブルがなくてもページは開き、全体がグレー表示(変更不可、ガイド枠なし)で *No cable* と出ます。ケーブルを差し直すと自動でTVに戻ります。TV Outputで **A** を押すと手動で再接続します。
- **Game Settings** — 4ページ:
  - **Graphics** — FPS Limit(30 / 60)、Frame Pacing(*Keep FPS* / *Keep Speed*)、Object Distance と Far Distance(100%〜300%)、Object Culling(*Original* / *Vertical*)、Screen Aspect(*16:9* / *4:3*。*4:3* はN64本来の画面をPSPの画面中央に表示し、左右は黒帯になります。TV出力がオンのときは TV Aspect が使われます)。
  - **Gameplay** — 元のルールを変える任意の設定(初期値はすべて *Off*):Improved Swimming、Improved Hanging、Enemy Bouncing、No Fall Damage、Exit Course Anytime、Keep Cap、Pause Anywhere、Character Movesets、Stay in Level After Star、Skip Act Select、Skip Intro Cutscene、Infinite Lives。Improved Swimming:Aを押し続けると速い平泳ぎを続けます。Improved Hanging:Aを押さなくても天井の金網にぶら下がり、速く移動します(AかBで手を離す)。Enemy Bouncing:敵に着地するときAを押していると高く跳ねます。Character Movesets:ルイージは高く跳び少しの間ふんばれる、キノピオは少し速く走る、ワリオは少し重い、ワルイージは少し高く跳ぶ(マリオは変わりません)。Skip Act Select:絵に入ると、まだ取っていない最初のスターから始まります(6つ全部あるときはいつも通り選びます)。ゲームのルールを変える設定なので、**遊ぶ前にファイル選択画面(SELECT)で** 設定します。ポーズ中はグレー表示になり、その旨が表示されます。マルチプレイの部屋では部屋のルールが優先されます(行はグレー表示)。Character Movesetsはホストが決める部屋のルールで、Improved Swimming、Improved Hanging、Enemy Bouncing、Skip Act Selectは部屋の中ではオフのままです。
  - **HUD** — 4:3 HUD、Always Show Health(体力メーターが満タンでも表示されたまま)、Hide HUD(プレイ中は残機・コイン・スター・体力を表示しない。ポーズ画面には表示されます)、Fast Text(メッセージの表示・ページ送り・閉じるのが速くなる。文章は同じ)、FPS Counter。
  - **Packs** — *Original textures* か、`EBOOT.PBP` と同じ場所の `texpacks` フォルダにあるパック(PC版向けテクスチャパックのPNGをダウンロードしたまま)。使用中のパックには *(In use)* と表示されます。
- **Controls** — ボタンを選んで **A** を押すと「Press a button」と表示されるので、割り当てたいPSPのボタンを押します(約5秒待機)。
  そのボタンが別の動作に割り当て済みなら、2つが入れ替わります。ほかに Stick Deadzone、Stick Response(*Original* / *Precise*:スティックをほぼ倒しきったときだけ全速力で走るので、小さな動きがしやすい)、Invert Horizontal Camera(Cボタン左右と、C上視点でのスティック)、Invert Vertical Camera(C上視点)、Center Camera(**△**、N64のLボタンでカメラをマリオの後ろへ)、Smooth C-Camera(Cボタン左右を押し続けると段階ではなくなめらかに回る。ジュゲムの通常カメラのみ)があります。初期値はすべて *Off* / *Original* です。
- **Multiplayer** — ファイル選択画面:ホストニナル、サンカスル、キャラクター(下記参照)。部屋の中(ポーズ):キャラクター、部屋のルール(2人とも閲覧のみ)、Leave Room。
- **Exit to Title**(リストの最後の行、ポーズ中のみ)— ゲーム起動時の画面であるマリオの顔に戻ります。**A** を押し、もう一度押して確定します。マルチプレイの部屋にいる間はグレー表示です(先に部屋を出てください)。

(メニューは英語です。)

### マルチプレイ(WLAN)

2台のPSPで、PSP本体の無線通信(アドホック:ルーターもインターネットも不要)を使って一緒に遊べます。sm64coopdx風で、各プレイヤーは自由に動き、別のコースにいることもできます。

1. 両方の本体で **WLANスイッチ** をオンにします(オフだとメニューのマルチプレイ行はグレーになります)。 **PSP Street(E1000)** にはWLANがないため、マルチプレイメニューは表示されません。
2. ファイル選択画面で **SELECT** でオプションメニューを開き、**オンライン** を選びます。そこで **キャラクター** を選びます:マリオ、ルイージ、青キノピオ、黄キノピオ、ワルイージ、ワリオ(2人が同じキャラクターを使うことはできません)。名前はPSPのニックネームです。
3. 1人が **ホストニナル** を選びます。そのページには **ヘヤを ツクル** と部屋のルール(名前表示、プレイヤー同士の接触、ふっとばし、スター取得時、ミスしたときのバブル、オープニングをとばす、どこでもポーズ、キャラごとの動き)があります。**ヘヤを ツクル** でメニューが閉じ、ホストは遊ぶセーブファイルを選びます。sm64coopdxと同じく、ルールは部屋を作る前にホストが決め、もう1人は見るだけです。2台の同期を保つため、部屋の中では変更できません。
4. もう1人は **サンカスル** を選び、一覧から部屋を選びます(ホストのニックネームとプレイヤー数が表示されます。**△** で再検索します)。

- 最大 **2人**。マルチプレイは常に30 FPSで動作します。
- 部屋は **ホストのセーブファイル** を使い、進行はそこに保存されます。クライアントはメモリ上のコピーで遊び、自分のセーブファイルは変更されません。
- **2人とも同じバージョン(US / JP / EU / SH)と同じリリースが必要です。** 別のバージョンやリリースの部屋は「チガウ バージョン」と表示され、参加できません。
- プレイ中は **Start → R: Options → オンライン** で部屋のルール(表示のみ)を確認でき、**ヘヤを デル** で部屋を出られます。接続が切れたりホストが部屋を閉じたりすると、クライアントはメッセージとともにファイル選択画面に戻ります。

### 保存場所

すべてメモリースティックの `PSP\SAVEDATA\SM64PORT\` にあります(PSP goで本体メモリーから起動した場合はそちら)。レポートはその中の `logs` フォルダに書き出されます:

| ファイル | 内容 |
|---|---|
| `sm64_save_file.bin` | ゲームの進行状況(スター、コインなど) |
| `sm64config.txt` | すべての設定(グラフィック、オーディオ、操作)をテキストで保存 |
| `logs\freeze.txt` | フリーズ後のみ:ゲームがその時何をしていたかの簡易レポート(トラブルシューティング参照) |
| `logs\crash.txt` | クラッシュ後のみ:ゲームが止まった場所(トラブルシューティング参照) |

`sm64config.txt` はメモ帳で開けます。各行は `名前 = 値` の形式です。最初からやり直すには、ファイルを削除する(または *Reset to Defaults* を使う)だけです。

---

## 5. トラブルシューティング

**`docker` が認識されない / 「The term 'docker' is not recognized」**
Docker Desktopが未インストールか、インストール前からPowerShellを開いていました。インストールして、**PowerShellを閉じ、新しいウィンドウを開いて** ください。

**「error during connect…」/「Cannot connect to the Docker daemon」/「docker daemon is not running」**
**Docker Desktop** を開き、**「Engine running」** と表示されるのを待ってからやり直してください。

**Docker DesktopがWSL 2または仮想化が使えないと表示する**
- 管理者権限のPowerShellで `wsl --install` を実行し、再起動します。
- BIOS/UEFIで仮想化(Intel VT-x / AMD SVM)を有効にします。

**「running scripts is disabled on this system」**
スクリプトを次のとおりに実行してください:`powershell -ExecutionPolicy Bypass -File .\build_psp.ps1`

**`Failed to open baserom.us.z64!`**(`jp`、`eu`、`sh` でも同様)
ROMの場所または名前が違います。**`Makefile` の隣** にあり、名前が正確に `baserom.<version>.z64` である必要があります
(拡張子を表示して `baserom.us.z64.z64` になっていないか確認)。

**`baserom.us.z64 has the wrong hash!`**(`jp`、`eu`、`sh` でも同様)
そのバージョンのROMではないか、形式が違います。[ステップ1](#ステップ1--romを確認する)をやり直してください。

**ビルドがエラーで止まる、または変更後に挙動がおかしい**
`-Clean` 付きで再実行してください:`powershell -ExecutionPolicy Bypass -File .\build_psp.ps1 -Clean`

**「No space left on device」**
ディスクの空きを作ってください(Dockerは数GB使います)。Docker Desktopの *Troubleshoot → Clean / Purge data* も使えます。

**ビルドがとても遅い**
初回は常に遅いです(ステップ5参照)。プロジェクトは通常のドライブ(ネットワークドライブ以外)に置き、重いプログラムは閉じてください。
Docker Desktop → Settings → Resources でCPUを増やせます。

**XMBにゲームが表示されない**
パスが正確に `PSP\GAME\SM64\EBOOT.PBP` と `PSP\GAME\SM64\SM64.PRX`(2ファイルとも同じフォルダ)で、PSPにカスタムファームウェアが入っているか確認してください。エラー付きのロード画面が出る場合は、`SM64.PRX` がないか別フォルダにあります。破損している場合は再コピーしてください。

**TV Outputを有効にしたら画面が真っ黒になった**
ゲームを再起動してください。TVを有効にして5秒もたなかった場合は、次回起動時にゲームが自動的にTV Outputを *Off* に戻し、PSPの画面を使います。

**ゲームがフリーズする**
約4秒間フレームが描画されないと、ウォッチドッグが `PSP\SAVEDATA\SM64PORT\logs\` に `freeze.txt` を書き出します(フリーズが続く間は4秒ごとに最大12秒まで更新)。メインスレッドの位置、各スレッドの待機先、GPUとオーディオプロセッサの状態、レベル/マリオの動作、バッテリー残量と電圧が記録されます。Issueにこのファイルを添付してください。本体全体が固まってコードが動かなくなると書き出せません。その場合は `freeze.txt` が *ない* こと自体が手がかりになります。

ゲームがクラッシュした場合(自動でシステムメニューに戻る)、その前に同じフォルダへ `crash.txt` を書き出します。エラー内容、発生したゲームコードの位置、そのスレッドのスタック上のコードアドレスが記録されます。ビルドしたバージョンを添えてこのファイルも添付してください(アドレスはそのビルドでのみ意味があります)。

**その他**
リポジトリのGitHubページで *Issue* を作成し、ビルド出力の最後の20〜30行を添付してください。

---

## 6. Linux / WSLでビルドする

LinuxのターミナルやDockerが動くWSLからも、同じDockerイメージを使えます。プロジェクトのルートでROM(例:`baserom.us.z64`)を置いた状態で実行します。他のバージョンは `VERSION=us` を `jp`、`eu`、`sh` に置き換えてください:

```bash
docker build -t sm64psp - < Dockerfile.psp
docker run --rm -v "$PWD:/sm64" -w /sm64 sm64psp make TARGET_PSP=1 pbp VERSION=us -j$(nproc)
```

成果物は同じく `build/<version>_psp/mario64/` の `EBOOT.PBP` + `SM64.PRX` です。(Linuxでは、Dockerが作ったファイルの所有者が `root` になります。必要なら `sudo chown -R $USER .` で直してください。)

**Dockerなし**:[PSPツールチェーン(pspdev)](https://github.com/pspdev/pspdev)と `python3`、`build-essential`/`audiofile` の開発パッケージをインストールし、次を実行します:

```bash
make TARGET_PSP=1 VERSION=us -j4        # ELF/PRXをビルド
make TARGET_PSP=1 VERSION=us pbp        # build/us_psp/mario64/{EBOOT.PBP,SM64.PRX} をビルド
```

サウンドは `libme-core` によりMedia Engineで動作します。EBOOTの隣に外部のサウンドPRXは不要です。

---

## 7. 開発者向け

詳細(gprofによるプロファイリング、元プロジェクトのその他のターゲット、プロジェクト構成)は[英語版README](README.md#7-for-developers)を参照してください。

リリースパッケージ(PCなしでインストールできるもの)の作成:`make TARGET_PSP=1 release VERSION=us -j8`(または `.\build_psp.ps1 -Version us -Release`)。インストーラーは `psp/installer/` にあります。`tools/psp/README.md` を参照。

プルリクエスト歓迎です。大きな変更はまずIssueで相談してください。

---

## 8. クレジット

**ゲームと逆コンパイル**

- **任天堂** — スーパーマリオ64(すべての権利は任天堂に帰属します)。
- **n64decomp/sm64** と全コントリビューター — すべての土台となる逆コンパイル。
- **sm64-port** — 逆コンパイルのポータブル(PC)版。60 fps用のフレーム補間システムは、その `enhancements/60fps.patch` に由来し、本リポジトリでPSP向けに調整しています。
- **Emill と MaikelChan** — `src/pc/gfx/` のC言語製Fast3Dレンダラー(ライセンスは `src/pc/gfx/LICENSE.txt`)。PSPのグラフィック層の基盤です。
- **queueRAM**(sm64tools)、**David Benepe**(n64graphics)、**Silicon Graphics**(IDOコンパイラ) — `tools/` に含まれるツール(それぞれ独自のライセンス)。

**PSP移植**

- **Hayden Kowalchuk(HaydenKow)** — 最初のPSP移植(2020年)。Gitの履歴上、最初のPSPグラフィックバックエンド(sceGu)、操作、テクスチャマネージャ、PSPビルドシステムの作者で、以降の作業はすべてこれを土台にしています。
- **z2442** — PSP移植を継続(VFPUによる頂点変換とクリッピング、Media Engine上のオーディオ)。このリポジトリの所有者です。
- **demmis98** — z2442のリポジトリでのPSP最適化と修正。
- **Edwintendo** — マルチプレイ(アドホック・WLAN)、JP・EU・シンドウ版、ROMからのインストーラー、TV出力、60fps、多数の修正(Claude(Anthropic)の協力により作成)。
- **z2442のOcarina of Time移植(oot-PSP)とDaedalus** — TV出力の補助モジュール(`psp/dvemgr`)はOoT移植のものを取り入れており、それはN64エミュレータDaedalusのPSP向け映像出力方式に基づいています。また、MEのデータを専用のキャッシュラインに置くというアイデア(`tools/psp/me_linkfile.py`)と、起動時にMEのキャッシュを初期化するアイデア(`src/pc/psp_me_entry.s`)は、このOoT移植のMedia Engineレンダラーに由来します。
- **ghurone / Sonic-R-PSP** — 頂点アリーナのキャッシュ、横方向クリッピングをGEに任せる発想、コンパイラフラグに関するヒントは、PSP向けSonic R移植に由来します。
- **beckerd([psp_mk64_portable](https://github.com/beckerd/psp_mk64_portable))と JustKidding23([Ocarina-of-Time-PSP](https://github.com/JustKidding23/Ocarina-of-Time-PSP)、[z2442/oot-PSP](https://github.com/z2442/oot-PSP)ベース)** — ゲームデータを同梱せず、初回起動時にPSP上でプレイヤー自身のROMから生成するというアイデアは、これらの2つのPSP移植(マリオカート64とゼルダの伝説 時のオカリナ)に由来します。このリポジトリのインストーラー(`psp/installer/`)は別個の実装で、テンプレートとマニフェストから `SM64.PRX` を再構築します。
- **sm64coopdx / sm64ex-coop** — マルチプレイの設計(同期、メニュー、通知、部屋の設定)の参考、Character Movesetsのアイデア(値はこの移植独自)、およびこの移植に合わせて調整したキャラクター(ルイージ、キノピオ、ワルイージ、ワリオ)のアセット(モデルとテクスチャ、HUDの顔アイコン、サウンドバンク、ボイスサンプル)の出典。ボイスは同プロジェクトでAndrat氏(ルイージ、ワルイージにも使用)、Dark the Eagle氏(ワリオ)、Ninten_King_64氏(キノピオ)のクレジットとなっています。sm64coopdxはsm64ex-coop(djoslinと貢献者)とDynOS(PeachyPeach)を基にしています。これらのアセットはそれぞれの作者に帰属し、このプロジェクトのライセンスの対象外です。マルチプレイに必要なため同梱しています。sm64coopdxはこれらのライセンスを公開していません。作者の方で削除やクレジットの変更を希望される場合はissueを作成してください。
- **SM64 Plus(Mors / MorsGames)** — オプションメニューの構成(カテゴリーの短いリストと、選択中の項目を説明する各ページ)と、次のオプションのアイデア:Exit Course Anytime(SM64 Plusの *Leave Any Time*)、No Fall Damage、Infinite Lives、Always Show Health、Hide HUD、Invert Horizontal / Vertical Camera、Center Camera、Smooth C-Camera(SM64 Plusの改良Cボタンカメラ)、Improved Swimming、Improved Hanging、Enemy Bouncing、Skip Act Select(SM64 Plusの *Skip Mission Select*)。SM64 Plusのコード・テキスト・グラフィックは一切使っていません。このメニューはゲーム本来のテキストボックスとフォントでゼロから書かれています。
- **Ship of Harkinian (HarbourMasters)** — Shindouのサウンドエンジンが使う新しいN64オーディオマイクロコードのC版(`src/sh/audio/mixer_sh.c`)は、同プロジェクトの `mixer.c`(sm64-portのミキサーから発展したもの)を基にしています。
- **sm64ex** — PC版のテクスチャパックの構成(ゲームのテクスチャ名を付けたPNGファイルを `gfx` フォルダに置く形式)。テクスチャパック対応はこの形式を読み込みます。パック自体は含まれておらず、各作者に帰属します。
- **stb_image(Sean Barrettと貢献者)** と **zlib(Jean-loup Gailly と Mark Adler)** — テクスチャパックのPNGの読み込み:`src/pc/gfx/stb/stb_image.h`(パブリックドメイン / MIT)と pspdev に含まれる zlib(zlibライセンス)。
- **Claude(Anthropic)** — この移植の後期のコード変更の大半を書いた、または共同で書いたAIアシスタント:60 fps対応とフレームペーシング、描画とGEの最適化、オプションメニュー、JP/EU/SH版への対応、WLANマルチプレイ、PCなしのインストーラー、ドキュメント。
- PSPプロジェクトに貢献した他のすべての方々、およびこのリポジトリのGit履歴に名前のある全員(`git shortlog -sn`)。

**使用ツール**

- ビルドに **pspdev**(PSPSDKとPSPツールチェーン)、テストに **PPSSPP**。

実際のゲームデータ(モデル、テクスチャ、音楽、効果音)はここでは配布して **いません**。ご自身が用意したROMから抽出されます。リポジトリとリリースに含まれるこの種のアセットは、sm64coopdxから取り入れたマルチプレイ用の追加キャラクターだけです(上記参照)。
ただし、リポジトリにはPSPのメニューでゲームを表示するために必要な、任天堂由来のファイルが一部含まれています(`psp/EBOOT/`:アイコン、背景画像、サウンド)。これらは本プロジェクトのライセンスの対象外で、権利は各権利者にあります。権利者の方で削除をご希望の場合はIssueを作成してください。
