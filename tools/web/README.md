# Geoputer BLE テスト

GeoputerのLNS・NUSを確認する開発用ページです。依存ライブラリやビルドは不要です。

リポジトリのルートで次のコマンドを実行し、PCのChromeで [http://localhost:8080/](http://localhost:8080/) を開きます。AndroidのChromeで別の端末からアクセスする場合は、HTTPSで配信してください。

```sh
python3 -m http.server 8080 --bind 127.0.0.1 --directory tools/web
```

## Geoputer Remote

現在地、区域地図、記録操作、ログ閲覧をまとめたリモート画面は `/webui/` から開けます。 [使用方法](webui/README.md)

## LNS

1. GeoputerをBLEリモートモードにし、ページで「接続」を押します。端末一覧で `Geoputer` を選び、求められたら本体の6桁のPINを入力します。入力後に「LNSを開く」を押します。
2. 「LN Feature を読む」で `04 00 00 00` を確認します。
3. 「購読開始」で位置通知を待ちます。未測位時は `00 00`、測位済みなら `84 00` と緯度・経度を含む10バイトが届きます。未測位中の通知間隔は約10秒です。
4. 購読を停止して通知が止まること、再開して通知が戻ることを確認します。切断後は接続からやり直せます。

ログは直近200件をブラウザー内に保持します。「JSONを保存」で取得できるファイルには測位座標が含まれます。ページから測位データを外部に送信する機能はありません。

`LN Feature` の読出しが成功した後、「NUSを確認して切断」で、現在のBLE接続を使ったままNUSを購読し、`sys.info` を確認できます。試験後は切断します。LNSとNUSで接続の挙動が異なるときに使います。

## NUS

コマンドの試験はNUS API 4に対応します。仕様書のJSON例を生電文欄で使う場合は、1行にまとめて入力してください。 [コマンド一覧](../../doc/BLE/controller-api/README.md)

API 4.3の `fs.write` にはJSONに続くバイナリ電文が必要です。JavaScriptからは `NusClient.writeFileChunk(id, { path, offset, total }, bytes)` に `Uint8Array` を渡せます。各区間の応答で返る `offset` を次の区間に使います。 [ファイル書込み仕様](../../doc/BLE/controller-api/fs.write.md)

[NUS テスト](nus.html)の「接続して確認」は、NUSのUUIDまたは名前 `Geoputer` で探索し、`optionalServices` を NUS → LNS の順で指定します。GATT接続後は操作を待ちます。本体に表示された6桁のPINを入力し、「NUSを開く」を押すと、同じ接続でNUSを取得・購読して `sys.info` を送ります。成功すると「NUS応答を確認」が表示されます。

「JSONを保存」で、接続の各段階、エラー、送受信電文を時刻付きで保存できます。GPSを含む電文を試した場合は座標も含まれます。

「接続の比較試験」の「NUSをすぐ開く（再試行テスト）」は、GATT接続直後にNUSを取得・購読し、1回のGATT書き込みで `/sys.info` を送ります。途中で失敗してもGATT接続が続いていれば、「待機して再試行」と「接続をキャンセル」を表示します。待機を選ぶと、失敗から1秒後に同じ接続で再試行します。購読済みの場合は `/sys.info` の送受信だけを再試行します。応答成功、切断、キャンセルで終了します。GATT操作がタイムアウトした場合は、接続をキャンセルしてください。ログには試行番号、操作、例外名、接続状態が残ります。

「接続の比較試験」の「LNSで接続」でPIN認証を済ませてから「NUSを開く」を押すと、`LN Feature` の応答で認証を確認して同じ接続をNUSに引き継ぎます。LNSサービスを取得してすぐNUSを開く比較は `/nus.html?filter=lns&optional-services=lns-first&primary-service=lns` の「接続して確認」で行えます。

実機で失敗した操作と成功した操作、その差分は[Windows版ChromeでのNUSペアリング検証](../../doc/BLE/chrome-nus-pairing.md)を参照してください。

1. 「機器情報」「設定値」「状態を読む」で、`sys.info`、`cfg.get`、`live.get` の応答を確認します。SDは不要です。
2. GPS・機器状態を選んで「購読開始」を押します。初期応答に購読IDが付き、続けてGPS通知が届きます。既定の最短通知間隔は1秒です。時差やバッテリー・充電状態が変化すると機器状態のNotifyが届きます。
3. 購読中にもう一度「購読開始」を押すと `busy` が返ります。「購読解除」で通知が止まり、再購読できます。本体を切断すると購読は終了します。
4. 記録状態を購読するか「記録状態を読む」で状態を取得し、記録制御ボタンで `log.set` を試します。SDカードが必要です。本体の `G` で操作した状態もNotifyに反映されます。
5. 生電文欄に `/sys.info` や `/live.get`、1行のJSON-RPC要求を入れると、送受信内容をそのまま確認できます。

「データセット情報」と地名検索は、選択済みのデータセットと辞書を使います。座標は緯度・経度の順に度で入力します。「複数点検索」は1行につき1点を入力すると、入力順の途中結果と最終応答をログに表示します。購読の「地名」を選ぶと `live.place` を確認できます。「本体を再起動」は停止・保存完了済みのときに使えます。

「区域格子」では、緯度・経度を度で入力し、幅・高さと圧縮方式を選びます。「矩形を読む」を押すと、行を受け取りながら区域コードごとに色分けして表示します。コード0は黒。受信セル数、バイナリのデータ部のバイト数、全体の取得時間が表示されます。同じ矩形で無圧縮とRLEを比較できます。途中で中止する場合は「切断」を使います。

[Geoputer BLEトランスポート仕様](../../doc/BLE/transport.md)

```sh
node --test tools/web/*.test.mjs
python3 tests/run_nus_requests.py
```

区域コードから地名を引くには、地図応答に含まれる `dataset` と、必要な区域コードを `codes` に入れて生電文欄から送ります。結果は送受信ログに入力順で表示されます。 [`geo.names` の電文例](../../doc/BLE/controller-api/geo.names.md)

「保存済みログ」の「一覧を読む」でログを選び、「表示」や「前の点」「次の点」で1点ずつ取得します。点番号に直接入力して移動することもできます。ファイル一覧と点取得の応答はページ下部の送受信ログに表示されます。

エクスポート一覧は、生電文欄から `fs.list` に `directory: "export"` を指定します。同じ欄で `fs.read` または `geo.block` を送ると、成功応答を受けてからバイナリをダウンロードします。`geo.block` の格子情報とブロック番号は送受信ログに表示します。電文例は [ファイル取得](../../doc/BLE/controller-api/fs.read.md) と [GLCブロック取得](../../doc/BLE/controller-api/geo.block.md) を参照してください。


## NUS単点検索の計測

Windows版Pythonで実行します。下の最初のコマンドでBleakを用意します。`--check` は `sys.info` の応答まで確認するため、単点検索に対応する前のファームウェアでも試せます。`--pair` を付けるとWindowsで未登録の端末に対してペアリングを開始します。PINを求められたら、Geoputerに表示された6桁をWindows側で入力してください。

```powershell
python -m pip install bleak
python tools/bench_nus_lookup.py --check
python tools/bench_nus_lookup.py --pair --check
```

`geo_lookup` 対応ファームで、使用中の地図の範囲内に離れた中心を2つ以上指定します。各群の同じ点を近接順と交互順で検索し、BLE往復時間の中央値、95パーセンタイル、最大値を表示します。次は全国の日本地図を選んだ場合の例です。CSVには群番号・点番号・応答時間を記録します。

```powershell
python tools/bench_nus_lookup.py --center 35.68124 139.76712 --center 34.70249 135.49595 --csv lookup.csv
```
