# Geoputer NUSコントローラ API仕様 v4

Geoputerの測位、地名、記録、SD、設定の状態を取得し、スマートフォンやPCでロガーのUIを構成するためのAPIを定める。クライアントは画面構成と操作確認を担当し、Geoputerは状態の管理、操作可否の判定、操作結果の通知を担当する。

[NUS電文仕様](nus-protocol.md)と[BLEトランスポート仕様](transport.md)の上位に置く。LNSは独立した測位サービスとして、同じBLE接続上で利用できる。実装済みのコマンドは[BLE通信仕様の概要](README.md)を参照。NUSの記録操作では、測位点の採用、保存、状態遷移、保存失敗時の扱いをGPSロガーモードに揃える。

[コマンド一覧](controller-api/README.md) · [初版で省ける仕様](controller-api/scope-review.md)

## 共通規則

- 要求と最終応答はJSON-RPC 2.0とし、`params` は名前付き、`id` は接続内で未完了の要求と重複しない整数または文字列とする。テキスト電文はUTF-8の1行を終端LFまで送る。
- XYZ JSONサブセットに従う。APIのキー名はASCII小文字の1語。座標などの数値は、各コマンドの項目表に記載した単位の整数で表す。JSON構造のネスト上限は16段とする。地名はUTF-8の実文字で送る。応答でJSONの制御文字を表す場合はJSON標準のエスケープを使える。不明な値は `null` とする。省略可能な項目は値を提供できる場合に含める。
- 通常応答は `result` または `error` を返す。途中結果は元の `id` と0始まりの `params.index` を持つ。Notifyは `event`、`data`、購読に属する場合は `subscription` を持つ。
- NUS操作はBLE認証の完了後に受け付ける。コントローラは同時に1件の要求を発行し、その最終応答を受けてから次を発行する。待機中にもNotifyを受信できる。
- 手動診断用に `/sys.info`、`/live.get`、`/log.get` を用意する。`/sys.info` と `/live.get` は同名のJSON-RPC要求、`/log.get` は記録状態を取得する `log.get` の別名として同じ処理を通す。最終応答は `id: null` とする。手動診断時も最終応答を待ってから次を送る。
- `sys.info` でAPIの版、対応機能、上限を取得する。アプリケーションが処理できる上限を超えた要求にはアプリケーションエラーを返す。整数の範囲は各項目の単位と上限に従う。

仕様書のJSON例は読みやすさのために改行とインデントを付けている。送信時は1行にまとめ、本文の末尾にLFを1個付ける。接続時に `sys.info` の `major` と対応機能を確認する。API 4.0で矩形転送と地名・ログ・ファイルの応答項目を更新した。4.1では保存済みログの情報とバイナリレコードの取得を追加した。4.2ではSD内の絶対パスとデータセットのファイル操作に対応した。4.3では `fs.write` の入力を単一バイナリモードへ移行した。

## 接続と状態購読

接続直後は `sys.info` を呼び、使える機能から画面を組み立てる。機能の実装有無と、現在の状態で操作可能かどうかは別の情報として返す。たとえばロガーを実装していても、SDが利用できなければ開始は無効となる。

| メソッド | 引数 | 結果 |
| --- | --- | --- |
| [`sys.info`](controller-api/sys.info.md) | なし | `major`、`minor`、`firmware`、`mode`、`capabilities`、`limits`。取得できる場合は `ble`、地図転送対応時は `map` |
| [`live.get`](controller-api/live.get.md) | `topics` 省略可 | `revision` と指定範囲の `state`。省略時は利用可能な全トピック |
| [`live.sub`](controller-api/live.sub.md) | `topics`、省略可の `interval` | `subscription`、`revision`、初期 `state`、適用した `interval` |
| [`live.unsub`](controller-api/live.unsub.md) | `subscription` | `unsubscribed`。解除済みの同一IDに再要求した場合は `false` |

`capabilities` は `live`、`geo_lookup`、`geo_names`、`geo_rect`、`geo_block`、`logger`、`files_read`、`files_write`、`settings_read`、`log_points`、`log_records`、`reboot` などの機能名の配列とする。`limits` は `request`、`interval`、対応する場合は `lookups`、`segment`、`range`、`entries`、`upload` を返す。現在の実装は `live`、`settings_read`、`logger`、`log_points`、`log_records`、`files_read`、`files_write`、`geo_lookup`、`geo_names`、`geo_rect`、`geo_block`、`reboot` を提供する。既定と最小の通知周期は1000 ms。対応トピックは `gps`、`system`、`logger`、`place` で、空の配列や未対応のトピックを明示指定した場合は `-32602 Invalid params` を返す。

### 状態の項目

#### GPS `gps`

| 項目 | 意味・単位 |
| --- | --- |
| `fix` | 有効な測位があるか |
| `sequence` | 測位サンプル番号。有効な測位がなければ `null` |
| `lat` | 緯度。度の1千万倍 |
| `lon` | 経度。度の1千万倍 |
| `timestamp` | GPSサンプルの時刻。UTCのUnix時刻をミリ秒で表す |
| `speed` | 対地速度。mm/s |
| `heading` | 真北基準の進行方位。0.01度単位 |
| `altitude` | 平均海面基準の標高。mm |
| `satellites` | 衛星数 |
| `reception` | 受信状態。 `waiting`、`no_data`、`no_fix`、`fix`、`unavailable` のいずれか |
| `age` | 最後に受理したNMEA文からの経過時間。ミリ秒。受信前は `null` |
| `hdop` | HDOPの100倍 |

未測位時は座標と測位に由来する速度・方位・標高が `null` になる。LNSの利用状況にかかわらず同じ項目を返す。

#### 地名 `place`

| 項目 | 意味 |
| --- | --- |
| `status` | 地名の解決状態 |
| `reason` | データセットが利用不能な場合の理由 `dataset_unavailable` |
| `sequence` | 検索に使ったGPSサンプル番号。任意座標の検索や無効化時は `null` |
| `dataset` | データセットの識別名 `id` と版 `rev` |
| `wordbook` | 使用した辞書の識別名 |
| `code` | 区域コード |
| `names` | 上位階層から順に並べた地名 |
| `lines` | 端末の書式で整形した地名。表示順に最大2行 |

#### 記録 `logger`

| 項目 | 意味・単位 |
| --- | --- |
| `state` | [現在の記録状態](#ロギング制御) |
| `session` | 記録セッション番号。未発行なら `null` |
| `started` | 記録の開始時刻。UTCのUnix時刻をミリ秒で表す |
| `elapsed` | 記録状態で経過した累計時間。ミリ秒。開始待ちと一時停止中は加算しない |
| `saved` | 保存した点数 |
| `buffered` | 保存待ちの点数 |
| `capacity` | バッファに保持できる最大点数 |
| `dropped` | バッファに入らず破棄した点数 |
| `filename` | 当該セッションのファイル名。確定前は `null` |
| `fault` | 直近の記録エラー。エラーなしの場合は `null` |
| `actions` | 現在実行できる操作。 `start`、`pause`、`resume`、`stop` から列挙する |

#### 機器 `system`

| 項目 | 意味・単位 |
| --- | --- |
| `mode` | 動作モード。 `ble_remote` |
| `clock` | 状態採取時点のシステムクロック。UTCのUnix時刻をミリ秒で表す |
| `timezone` | UTCに足すと現地時刻になる差。分 |
| `sd` | SDの状態。 `unknown`、`no_card`、`mounted`、`unmounted`、`unsupported`、`failed`、`needs_setup` のいずれか |
| `battery` | バッテリー残量。% |
| `charging` | 充電中か |
| `dataset` | 利用可能なデータセットの識別名 `id` と版 `rev`。利用不能時は `null` |

GPS詳細だけを表示する場合は `topics: ["gps"]`、記録状態だけを読む場合は `log.get` を使う。LIVE画面は必要なトピックを組み合わせる。記録操作中もGPS受信状態は独立して更新される。

BLEモードでは時刻確定後にSDを確認する。SDの確認完了までは `sd` は `unknown`、選択データセットの検証完了までは `dataset` は `null`。バッテリー残量、充電状態、時差、手動時刻の設定、明示的なGPS時刻の採用は機器状態の変化として通知する。時計の経過は、応答や状態変化を送る時点の時刻に反映する。

### Notify

| イベント | 内容 | 配信条件 |
| --- | --- | --- |
| `live.gps` | `revision` と `gps` | 指定周期で最新の受信状態と測位データを配信。FIXの取得・喪失は周期を待たずに送る |
| `live.place` | `revision` と `place` | 地名の解決状態または区域・地名が変化したとき。検索に使った `sequence` を返す |
| `live.state` | `revision` と変更された `logger`、`system` の一方または両方 | 記録状態やSD状態の変化は送信可能になり次第、件数や残量など継続的な変化は最新値にまとめて送る |

Notify購読は1接続につき同時に最大1件とする。必要なトピックを1回の `live.sub` の `topics` にまとめ、同じ `subscription` で受け取る。購読中の `live.sub` は `busy` を返し、既存の購読は継続する。購読対象や周期を変える場合は、`live.unsub` の応答を受けてから新たに購読する。

購読の確立と初期状態は同じ状態更新の境界で採取する。初期応答を終端LFまで送った後、購読対象のトピックの更新をNotifyで送る。初期応答とNotifyが購読中の状態を構成し、操作の最終応答は操作結果を返す。`live.get` と `log.get` は購読中も単発の状態取得に使える。

Notifyは更新対象のトピック全体を返す。各トピックの `revision` は初期応答より大きく、同じ購読の同じトピックでは送信順に増加する。複数トピックの同じ更新には同一の番号を使える。端末は送信待ちの状態をトピックごとに最新値で置き換えるため、番号は飛び得る。送信を始めた電文は終端まで送る。購読解除の要求を出した後に届いた同じ購読IDのNotifyは破棄する。切断時は購読を破棄し、再接続時は初期状態を取得し直す。

`place.sequence` は検索に使った測位点を示す。同じ区域・地名が続く場合は再通知を省略できる。測位喪失、データセット・辞書の切替、データセットまたはSDの利用不能を端末が検出したら、以前の条件で実行中の検索結果と未送信の旧地名を破棄し、`place` の無効化を通知する。無効化時の `sequence` は `null` とし、前回結果の `code`、`names`、`lines` は省略する。

電文例は [`live.sub`](controller-api/live.sub.md) を参照。

## 逆ジオコーディングと区域データ

| メソッド | 引数 | 結果 |
| --- | --- | --- |
| [`geo.dataset`](controller-api/geo.dataset.md) | なし | 選択中の `id`、`rev`、`title`、`wordbook`、利用できる `wordbooks` |
| [`geo.lookup`](controller-api/geo.lookup.md) | `lat`、`lon` | `place` と同じ構造。任意点検索の `sequence` は `null` |
| [`geo.batch`](controller-api/geo.batch.md) | 順序付きの `points` | 入力順に1点ずつ途中結果を返し、最終応答に処理件数と `wordbook` を返す |
| [`geo.names`](controller-api/geo.names.md) | 任意の地図参照 `dataset` と地名コードの配列 `codes` | 入力順にWordbookで地名を引き、最終応答に処理件数と `wordbook` を返す |
| [`geo.rect`](controller-api/geo.rect.md) | 中心座標、寸法、`encoding` | 元の格子の区域コード |
| [`geo.block`](controller-api/geo.block.md) | 点の座標 | 点を含むGLCブロックの元データ |

検索には選択済みのデータセットと辞書を使う。座標の有効範囲は緯度±90度、経度±180度。`place.status` は `pending`、`ok`、`out_of_coverage`、`unavailable` とする。`geo.names` はWordbookの範囲外のコードに `not_found` を返す。座標が地図の範囲外の場合は正常な検索結果として `code: 0`、`names: []` を返す。`names` は上位から下位の順。端末の地名書式で整形済みの文字列を提供できる場合は、表示順に最大2行を `lines` に含める。取得できないデータセット由来の項目は省略できる。区域コードは `dataset` の `id` と `rev` と組にして扱う。辞書は `wordbook` で識別する。複数点の処理中に利用可能な別のデータセットや辞書へ切り替わった場合は `stale_state` で終了する。

### データセット利用不能

BLEモードでは、端末自身の現在地検索で128×128セルの区域コードキャッシュを更新する。`geo.lookup` と座標指定の `geo.batch` は、点ごとにこのキャッシュを参照し、範囲外の点だけSDから読み出す。現在地検索と各地名APIは、管理情報込み4 KiBの階層名キャッシュを共有する。

未選択、検証失敗、読出し障害、SDなし・抜去などで選択データセットを利用できないときは、`geo.dataset`、`geo.lookup`、`geo.batch`、`geo.names` と地図転送APIの失敗を共通のアプリケーションエラー `-32010` と `error.data.reason: "dataset_unavailable"` で返す。処理中に利用不能になった場合にも同じ理由を使う。単一バイナリ電文の送信中に読出しを続けられない場合は、NUS電文仕様に従って切断する。

ライブ購読では、端末がSDの状態変化を検出した時点で `system` を更新する。カード検出信号を利用できる場合は早期検出に使える。SDへのアクセス失敗などで利用不能が判明した時点での検出も許容する。データセットが利用不能になったときは、地名を `status: "unavailable"`、`reason: "dataset_unavailable"` として無効化する。GPSだけが未測位の場合は `status: "unavailable"`、利用可能なデータセットで検索結果を待つ間は `status: "pending"` とする。同時に複数のトピックが変わる場合、各購読対象にその状態を通知する。GPSと時計の配信はSDの状態から独立して続ける。ログの記録・閲覧はSDの利用可否で判定し、データセットの選択や状態からは独立する。

## マップデータの転送

各方式は任意機能であり、`sys.info` の機能名と `map` で上限と対応値を返す。`geo.rect` と `geo.block` は元の格子を等倍で扱う。実距離に合わせた座標変換や描画時の投影は受信側で行う。

要求の中心・点の座標は度の1千万倍。元格子のセルは、座標に元格子の1度あたりのセル数を掛け、最寄りの整数に丸めて選ぶ。ちょうど中間なら絶対値の大きい側を取る。矩形要求では、選んだセルが左上から数えて列 `floor(width/2)`、行 `floor(height/2)` に来るよう出力格子を置く。東に経度が増え、南に緯度が減る。経度±180°、緯度±90°の外側のセルはコード0で埋め、要求の寸法は維持する。経度の折り返しは行わない。

途中結果の `grid` は格子の位置と寸法を表す。

| 項目 | 意味・単位 |
| --- | --- |
| `north` | 左上セル中心の緯度。度の10億倍 |
| `west` | 左上セル中心の経度。度の10億倍 |
| `east` | 東方向へ1セル進む経度差。度の10億倍の正整数 |
| `south` | 南方向へ1セル進む緯度差の絶対値。度の10億倍の正整数 |
| `width` | 東西方向のセル数 |
| `height` | 南北方向のセル数 |
| `dataset` | 参照するデータセットの識別名 `id` と版 `rev` |

矩形全体を同じデータセットと版で読み出す。転送中に版の不一致を検出した場合は接続を閉じる。クライアントは最終成功応答を受けて全体を取得済みにする。

引数の型や形式の誤りは `Invalid params`。広告された寸法・セル数・バイト数の上限を超えた場合は `limit_exceeded`、対応していない方式や形式は `unsupported`。どちらも共通アプリケーションエラー `-32010` で返す。

## ロギング制御

| メソッド | 引数 | 成功応答の意味 |
| --- | --- | --- |
| [`log.get`](controller-api/log.get.md) | なし | 現在の `logger` と `revision` を返す |
| [`log.set`](controller-api/log.set.md) | `state`、操作対象の `session` | 目標状態を指定し、受付結果と対象セッションを返す |

記録操作は、`recording`、`paused`、`stopped` の目標状態を指定する。成功応答は `accepted: true` と対象の `session` を返す。実際の状態と操作可否は `logger` トピックの `state` と `actions` に反映する。次の表は操作可能な場合の遷移を示す。前提条件を満たさない操作は `actions` から除き、要求の実行時にも確認する。

| 現在の状態 | 操作または結果 | 次の状態 |
| --- | --- | --- |
| `stopped` | 開始。新しいセッションを開く | `starting` |
| `starting` | 開始・再開の後に届いた有効な測位点を初めて記録バッファへ受け入れる | `recording` |
| `starting` / `recording` | 一時停止。新しい点の受付を止め、未保存分の書込みを要求する。同じセッションを維持する | `paused` |
| `paused` | 再開。同じセッションで新しく届く測位点を待つ | `starting` |
| `starting` / `recording` / `paused` | 停止。新しい点の受付を止め、未保存分の書込みとファイルの終了を要求する | `stopping` |
| `stopping` | 保存と終了が完了する | `stopped` |

`stopping` はStorageがファイル終了処理中であることを示す。すぐ完了した場合やNotifyを集約した場合は `stopped` が直接届き得る。記録点がないまま停止した場合、ファイルが作られないことがある。保存・終了要求の受付に失敗した場合はアプリケーションエラーを返す。受付後に保存や終了に失敗した場合は `fault: "io_error"` と保存状況を `logger` に反映し、ロガー既存の再試行処理に従う。`stopping` の間は新規開始を受け付けない。

APIのセッション番号 `session` は符号なし32ビットのJSON整数。番号の発行前は応答で `null` を返す。端末が新しい記録セッションを開始するたびに連番を発行し、`4294967295` の次は `1` に戻る。`0` は発行しない。一時停止、再開、BLEの再接続では同じ番号を使う。番号は現在の起動中に有効で、再起動後は状態を取得し直す。ログファイルに保存する識別子とは別に管理する。

新規開始は `session` を省略し、進行中の記録を操作する場合は現在の `session` を指定する。セッションIDが異なる操作は `stale_state`。目標状態に到達済みならその状態を維持して成功する。処理待ちや終了中は `busy`、SDなど前提となるリソースを利用できない場合は `unavailable`、対象状態への遷移が定義されていない場合は `invalid_state`。応答を受け取れず切断した場合は、再接続後に `log.get` で状態を確認してから再操作する。BLE切断による購読終了とGPS記録の停止は独立とし、対応構成で既に始まった記録は切断後も継続する。

## ログ閲覧とファイル取得

`log_points` 対応構成では、`fs.list` の `logs` 一覧と `log.point` で測位点の文字表示を構成できる。`log.point` は指定された点番号の1レコードをJSONで返す。前後移動、スキップ、先頭・末尾への移動はクライアントが点番号を変えて要求する。

| メソッド | 引数 | 結果 |
| --- | --- | --- |
| [`fs.list`](controller-api/fs.list.md) | `directory`、`cursor`、`limit` | ページ内の項目と次の `cursor`。最終ページは `null`。`logs` の項目には算出可能な記録点数を含める |
| [`log.point`](controller-api/log.point.md) | `file`、`version`、`index` | 指定点の時刻・測位データ |
| [`log.info`](controller-api/log.info.md) | `file`、`version` | DAT形式、件数、記録開始時刻 |
| [`log.record`](controller-api/log.record.md) | `file`、`version`、`index`、`count` | 指定範囲のDATレコード。最終応答に送信件数とEOFを返す |
| [`fs.read`](controller-api/fs.read.md) | `file`、`version`、`offset`、`length` | 要求範囲のバイナリ電文。最終応答に送信済みバイト数とEOFを返す |

`log_records` 対応時は `log.info` と `log.record` を使える。ファイルダウンロードは `files_read` 対応時に使える。ログの1点取得は独立した機能とする。公開パスはFile Gliderと共通で、`/geoputer/dataset`、`/geoputer/logs`、`/geoputer/export` を使う。ファイルの取得は一覧で返るIDと版を指定する。版の照合は名前、サイズ、FAT更新日時に基づく。これらが一致する差し替えは検出できない。

`files_write` 対応時は、未使用のデータセットに対して [ファイル操作](controller-api/fs.write.md) を行える。

## バイナリ単一モード

アップロードは `fs.write` の `params.binary` に `mode: "single"` を指定し、要求のLF直後にデータを送る。詳細は [ファイル操作](controller-api/fs.write.md) を参照。

ファイル範囲、ログレコード、地図データは、途中結果の `params.binary` に `mode: "single"` を付ける。`format` を明示する場合は `chunk_u16le` から始め、追加のエンコーディングとデータの種類をセミコロンで連結する。省略時は各転送APIの既定値を使う。総バイト数を先に求める必要はなく、ゼロ長チャンクでテキストストリームに戻る。チャンクヘッダ・終端・エラーの規則は [NUS電文仕様](nus-protocol.md#単一モードのチャンク転送) に従う。

1要求に複数の単一バイナリ電文を使う場合は、各途中結果に `params.index` を付け、各電文を閉じてから次へ進む。`geo.rect` は矩形全体を1件の単一バイナリ電文で送る。途中結果と最終応答は同じ `id` を使う。Notifyは同方向のバイナリ電文の合間に送れる。

ファイル範囲の上限は `sys.info` の `range`。ファイル末尾で返却が0バイトの場合は切替を省略する。データがある場合、クライアントはバイナリ電文と成功応答の両方を受けた時点でその範囲を取得済みにする。0バイトの場合は成功応答だけで完了する。次のオフセットは、要求の `offset` と成功応答の `bytes` の和。再接続後も最後に確定した位置から再開できる。StorageはSDから順に読み出し、ファイル全体をRAMに保持しない。 [`fs.read` の電文例](controller-api/fs.read.md)

## システム操作と設定の参照

| メソッド | 引数 | 結果 |
| --- | --- | --- |
| [`cfg.get`](controller-api/cfg.get.md) | なし | 公開対象の設定の現在値 |
| [`sys.reboot`](controller-api/sys.reboot.md) | なし | 受付を返し、応答送信後に現在のモードへ再起動する |

設定APIは読み出し専用とする。記録間隔、SD保存間隔、時刻同期方式、タイムゾーンなどの現在値を返す。公開する項目は `cfg.get` で定義する。再起動は記録・保存・ファイル転送中には受け付けず、成功応答は再起動の受付を意味する。クライアントは再接続後に状態を取り直す。

## エラー

構文と要求形式の誤りにはJSON-RPC標準のエラーコードを使う。仕様にないコマンドは `-32601 Method not found`、定義済みで提供されないコマンド・方式は `-32010` の `unsupported` とする。索引の範囲外、既知の機能への非対応、アプリケーションの処理上限の超過を含む操作上の失敗は、共通のアプリケーションエラー `-32010` で返す。`error.data.reason` には必要に応じて個別コマンドに記載した理由を付ける。受信電文そのものの長さの上限は、NUS電文仕様のエラー処理に従う。

クライアントは応答と通知の到着順に依存せず、応答は `id`、途中結果は `id` と `params.index`、Notifyは `subscription` とトピックで対応付け、トピックごとに `revision` で順序や重複を判定する。テキスト電文やバイナリ電文の境界を確定できないときは、[NUS電文仕様](nus-protocol.md)に従い切断する。

## 実装状況

状態取得と購読、逆ジオコーディング、複数点検索、区域コードの地名変換、記録制御・閲覧、設定参照、再起動を実装済み。地図転送は `geo.rect` と `geo.block`、ファイル参照は `fs.list` と `fs.read` を提供する。データセットの配置には `fs.mkdir` と `fs.write` を使える。
