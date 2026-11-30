# ローカルリリースの作成

リポジトリのルートで次を実行する。

```sh
python3 tools/build_release.py
```

スクリプトは`application/Version.h`の`ApplicationVersion`を採用し、PlatformIOの`cardputer-adv`環境でファームウェアをビルドする。続けてGaluchat GIS SDKの`release/`を入力として、既存の`tools/build_mapsets_from_sdk.py`で44セットの実機用マップセットを一時領域へ再生成する。SDKの配置を変えた場合は`--sdk-release`、PlatformIOの実行ファイルを自動検出できない場合は`--pio`を指定する。

成功時は`release/`直下へファームウェアBINを2種類、マップセットごとのZIPを44個、Geoputer本体の`LICENSE`、`AUTHORS.md`、書込み方法を記した`FLASHING.md`を置く。GitHub Releaseでは、生成したファイルを`ApplicationVersion`に対応するタグへそのまま配置する。`release/`はGitの管理対象外とする。出力先にファイルが存在する場合は上書きせず停止する。

```text
geoputer-v<version>-standalone-0x10000.bin
geoputer-v<version>-m5burner.bin
FLASHING.md
LICENSE
AUTHORS.md
jp-n03-y2026-1.zip
jp-est-y2020-2.zip
...（マップセットごとに1個）
```

スタンドアロン版はアプリ領域`0x10000`だけを更新するBINであり、既存の起動ローダーとパーティション表を前提とする。M5Burner用は起動ローダー`0x0`、パーティション表`0x8000`、OTA初期値`0xe000`、アプリ`0x10000`を統合したBINで、Flash先頭`0x0`から書き込む。M5Burnerへスタンドアロン版を登録すると起動領域が壊れるため、公開には必ずM5Burner用BINを使う。統合BIN中のNVS領域は`0xFF`で埋められ、書込み時に内部設定が初期化される。microSDカードは対象外である。

各ZIPは1つのマップセットであり、ZIP直下に`dataset.ini`、`map.glc`、そのマップで利用できる全言語のWordbook、`README.md`、出典・利用条件を示す`NOTICE-map.md`と`NOTICE-en.md`を置く。必要なセットには`NOTICE-ja.md`も置く。ZIP内にディレクトリは作らない。現在は44セットすべてに英語、うち日本の3セットに日本語も収録する。`dataset.ini`の言語セクションと初期言語は変更せず、選択したマップで全Wordbookをすぐに利用できる。端末が生成する索引ファイル`_mapindex.dat`は収録しない。アラート設定は端末のNVSに保存する。ZIPにチェックサム一覧は収録せず、スクリプト内で全エントリのCRCとINIの参照先を検査する。

端末は`/geoputer/dataset/<識別名>/`を認識する。`<識別名>.zip`を同名のディレクトリへ展開し、そのディレクトリをSDカードの`/geoputer/dataset/`へコピーする。たとえば`jp-n03-y2026-1.zip`なら`/geoputer/dataset/jp-n03-y2026-1/dataset.ini`となる。同梱された言語は設定画面で切り替えられる。

開発中に既存ファームまたは既存`mapsets/`で包装処理だけを試す場合は、`--skip-firmware-build`または`--mapsets mapsets`を指定できる。正式な生成ではどちらも指定せず、ファームとマップセットを新規に生成する。
