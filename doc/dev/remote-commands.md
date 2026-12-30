# モード別コマンド対応表

各モードの欄に、利用できる通信経路を示す。複数の経路を使える場合は `/` で併記し、×は未対応とする。実行時の条件と応答形式は備考を参照。

| コマンド・操作 | GPSロガー | BLEリモート | Wi-Fi管理 | USBマスストレージ | 備考 |
| --- | :---: | :---: | :---: | :---: | --- |
| `/sys.info` | CDC | CDC / NUS | CDC | CDC | 接続先のモードと機能を確認する。CDCでは簡易情報を返す。 |
| `/key <キー>` | CDC | CDC | CDC | CDC | キー操作を要求する。USBマスストレージではSDへ画面を保存する `/key ctrl-c` は使えない。 |
| `/ss` | CDC | CDC | CDC | CDC | JSONヘッダー、画面のバイナリ、最終応答の順に返す。SDへの保存は行わない。 |
| `dataset.apply` | CDC | × | × | × | JSON-RPC。SDに配置済みのデータセットと辞書を適用する。画面や記録の状態によって実行できない場合がある。 |
| `sys.info` | CDC | CDC / NUS | CDC | CDC | JSON-RPC。通信経路ごとの機能と上限を返す。GPSロガーのCDCでは参照トピックも返す。 |
| `cfg.get` | CDC | NUS | × | × | 公開対象の設定値を読み出す。 |
| `sys.reboot` | × | NUS | × | × | 記録の停止とファイル終了が完了し、閲覧要求の処理中でない場合に受け付ける。 |
| `live.get` | CDC | NUS | × | × | CDCのトピックは `gps`、`system`、`logger`。スラッシュ形式の `/live.get` も使用可。 |
| `live.sub` | × | NUS | × | × | ライブ通知を購読する。1接続につき1購読。 |
| `live.unsub` | × | NUS | × | × | ライブ通知の購読を解除する。 |
| `log.get` | CDC | NUS | × | × | 記録状態を読む。スラッシュ形式の `/log.get` も使用可。 |
| `log.set` | × | NUS | × | × | 開始、一時停止、再開、停止を要求する。 |
| `log.point` | CDC | NUS | × | × | 保存済みログの1点を読む。 |
| `log.info` | CDC | NUS | × | × | 保存済みDATの形式・記録点数・開始時刻を読む。 |
| `log.record` | CDC | NUS | × | × | 指定した範囲のDATレコードをバイナリで読む。 |
| `geo.dataset` | CDC | NUS | × | × | 現在選択中のデータセットの情報を読む。 |
| `geo.lookup` | CDC | NUS | × | × | 1座標の区域を検索する。 |
| `geo.batch` | CDC | NUS | × | × | 複数座標の区域を検索する。 |
| `geo.names` | CDC | NUS | × | × | 区域コードから辞書の地名を読む。 |
| `geo.rect` | CDC | NUS | × | × | 地図の矩形を読む。 |
| `geo.block` | CDC | NUS | × | × | 指定座標を含むGLCブロックを読む。 |
| `fs.list` | CDC | NUS | × | × | 公開ディレクトリの一覧を読む。CDCは数値カーソル。 |
| `fs.read` | CDC | NUS | × | × | ファイルの指定範囲を読む。CDCは1要求の応答を最大4 KiBのチャンクに分けて連続送信する。 |
| `fs.mkdir` | CDC | NUS | × | × | 未使用データセット用のディレクトリを作成する。 |
| `fs.remove` | CDC | NUS | × | × | 未使用データセットのファイルまたはディレクトリを削除する。 |
| `fs.move` | CDC | NUS | × | × | 未使用データセットのファイルまたはディレクトリを移動する。 |
| `fs.write` | CDC | NUS | × | × | CDCは `ready` の後に全体を送る。NUSは要求行の直後に1区間を送り、応答の `offset` から続ける。 |
| `fs.cancel` | CDC | NUS | × | × | この接続のアップロードを取り消す。CDCで受信中に使うには、開始時にキャンセル対応形式を指定する。 |
| `GET /api/status` | × | × | HTTP | × | 機器・設定・SDの状態を読む。 |
| `GET /api/list` | × | × | HTTP | × | ディレクトリの一覧を読む。 |
| `GET /api/info` | × | × | HTTP | × | 対象パスの存在と種別を調べる。 |
| `GET /api/text` | × | × | HTTP | × | テキストファイルを読む。 |
| `GET /api/download` | × | × | HTTP | × | ファイルをダウンロードする。 |
| `POST /api/upload` | × | × | HTTP | × | ファイルをアップロードする。 |
| `POST /api/save` | × | × | HTTP | × | 編集したテキストを保存する。 |
| `POST /api/mkdir` | × | × | HTTP | × | フォルダーを作成する。 |
| `POST /api/delete` | × | × | HTTP | × | ファイルまたはフォルダーを削除する。 |
| `POST /api/exit` | × | × | HTTP | × | Wi-Fi管理を終了してGPSロガーへ戻る。 |
| 測位情報の購読 | × | LNS | × | × | 現在の測位情報を通知する。 |
| 電池残量の読出し・購読 | × | Battery Service | × | × |  |
| ファイル一覧・取得 | × | Adafruit File Transfer | × | × |  |
| アップロード・フォルダー作成・削除・移動 | × | Adafruit File Transfer | × | × | 未使用データセットの範囲で操作できる。 |
| SDカードの読み書き | × | × | × | USB MSC | PCからSDカードをドライブとして扱う。 |
| 診断出力の受信 | CDC | CDC | CDC | CDC | 購読不要の `debug` 通知。応答と同じ送信経路を使う。 |

- GPSロガーで省電力「最大限」によりUSBが無効な場合はCDCを利用できない。各モードで通常画面が表示され、CDCが開通してから要求を送る。USBモードで端末側のログ変換に切り替えると、MSCとCDCがともに切断される。
- BLEリモートのCDCコマンドにはBLE接続・認証は不要。NUSコマンドは認証済みのBLE接続とNUSの通知購読が必要。AppのループではNUSの後にCDCを処理する。
- GPSロガーの[CDC参照API](application.md#gpsロガーの参照api)と[保存済みログと地図の詳細参照](application.md#保存済みログと地図の詳細参照)は、要求の `id` を応答に返す。CDCの自発通知は診断用の `debug`。
- GPSロガーのCDCファイル操作の引数・バイナリ応答は[ファイルの一覧と取得](application.md#ファイルの一覧と取得)を参照。
- CDCとNUSでは同名メソッドでも転送手順が異なる。[CDCのアップロード](application.md#ファイルのアップロード)と[NUSのアップロード](../BLE/controller-api/fs.write.md)を参照。
- NUSのファイル操作とAdafruit File TransferはSDの作業領域を共用する。書き込み対象は未使用データセットの範囲に限る。Wi-FiのHTTP POSTには管理画面のセッション情報が必要。

[CDCの電文と操作条件](application.md#usb-cdcコマンド) · [NUSコントローラ API仕様](../BLE/controller-api.md) · [BLEトランスポート仕様](../BLE/transport.md) · [Wi-Fi管理モード仕様](19_Wi-Fi管理モード仕様.md)
