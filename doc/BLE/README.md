# Geoputer BLE通信仕様

GeoputerはBLEペリフェラルとして、制御・データ取得の電文をNordic UART Service（NUS）で、現在の測位情報をBluetooth SIGのLocation and Navigation Service（LNS）で提供する。保存済みファイルはAdafruit File Transfer、電池残量はBattery Serviceで取得できる。各サービスは同じBLE接続上で利用できる。

BLEはシステム設定から選ぶ独立した起動モードである。本体で時刻確定後にLNS、NUS、Adafruit File Transfer、Battery Serviceを広告する。未登録のクライアントが認証を要する操作を行うと、パスキーを本体に表示する。LNSクライアントは `Location and Speed` を購読して現在位置を受け取る。NUSでは `sys.info`、`cfg.get`、`live.get`、`live.sub`、`live.unsub`、`log.get`、`log.set`、`fs.list`（`logs`・`export`）、`fs.read`、`log.point`、`geo.dataset`、`geo.lookup`、`geo.batch`、`geo.names`、`geo.rect`、`geo.block`、`sys.reboot` を利用できる。Liveの対応トピックは `gps`、`system`、`logger`、`place`。本体の `G` とNUSの記録操作は同じログを制御する。「時刻を設定」はログの停止と保存が完了しているときに使える。時刻編集中にNUSから記録を開始すると、入力とGPS時刻の取得待ちを取り消して動作設定に戻る。試験手順は[BLEテスター](../../tools/web/README.md)を参照。本体のEscまたはDelから終了を確定すると、GPSロガーモードに切り替えて再起動する。

「0 → システム設定 → BLE PHY」で1M（既定）／2Mを選ぶ。左右キーで値を変更し、別の行へ移動するかEnterを押すと保存する。編集中にEscまたはDelを押すと元の値に戻す。起動中の設定と異なる値を保存すると、再起動後に有効になる旨を表示する。

広告と認証はどちらの設定でも1Mで始める。2M設定では認証から2.5秒後に送受信とも2Mを要求する。実際の送受信PHYは `sys.info.ble` で確認できる。接続相手によっては2Mへ切り替えた後に切断される。その場合は本体で1Mを選び直し、再起動する。WindowsとRealtekアダプターの検証では、2Mへの切替直後に通信が途絶え、リンクの監視タイムアウトで切断された。

状態画面の `0` から、本体で動作設定を変更できる。設定を開いている間も同じGPSタスクとBLE接続を使う。設定の保存先はGPSロガーモードと同じNVSで、モード変更は本体で確認してから再起動する。操作は[利用者向けマニュアル](../user-manual.md#8-bleで現在位置を受け取る)を参照。

| 文書 | 規定する範囲 |
| --- | --- |
| [BLEトランスポート仕様](transport.md) | GATTサービス、広告、接続寿命、NUSのバイト搬送、LNSの測位通知、Adafruit File Transfer、Battery Service |
| [NUS電文仕様](nus-protocol.md) | テキスト電文の境界、3つの交換モデル、バイナリ転送への切替 |
| [NUSコントローラ API仕様](controller-api.md) | 状態取得・購読、逆ジオコーディング、記録制御、ログ閲覧、ファイル取得、設定の参照 |

Windows版ChromeのPIN入力、LNSとNUSの登録順の比較、Adafruit File Transferの認証手順は[BLEペアリングの検証記録](chrome-nus-pairing.md)を参照。

L2は本書で扱う接続・搬送層を指す。NUS電文はその上位に置く。設計のベースはXYZの `doc/specifications/トランスポート` と `doc/specifications/プロトコル` で、Geoputer向けの取り決めはこのディレクトリに記載する。
