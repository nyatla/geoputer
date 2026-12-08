# BLEトランスポート仕様

## 役割とサービス

GeoputerがBLEペリフェラル兼GATTサーバー、スマートフォンやPCがセントラル兼GATTクライアントになる。Geoputerのアプリケーション用GATTサービスは次の2つとする。

| サービス | UUID | 用途 |
| --- | --- | --- |
| Nordic UART Service（NUS） | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` | 管理電文とファイル転送 |
| Location and Navigation Service（LNS） | `0x1819` | 現在の測位情報 |

BLEモードはLNSとNUSを同じGATTサーバーに登録・広告する。NUSのバイト搬送を提供する。要求解析の規則は[NUS電文仕様](nus-protocol.md)で定める。

XYZのロールサービス、Ethereumアドレスによる個体識別、NPC名による識別は適用対象外とする。GAPやGATT自体の標準サービスはBLEスタックに従う。

## 広告と探索

BLE転送が有効な間は接続可能広告を行う。広告はGeneral DiscoverableとBR/EDR Not Supportedのフラグ、および登録したサービスのUUIDを含む。スキャンレスポンスにはローカル名 `Geoputer` を載せる。座標やファイル情報は接続後の各サービスを通じて公開する。

NUSは複数製品で使用されるため、NUSのUUIDだけではGeoputerを識別できない。クライアントはローカル名を選択の目安にし、接続後のサービス探索で使用する特性を確認する。

## 接続と切断

同時接続は1件とする。利用者が本体でBLE転送を有効にした状態で接続を受け付け、NUSの電文交換とLNSの位置通知には暗号化・認証済み接続を使用する。本体のポップアップに6桁のパスキーを表示し、接続先で入力する。認証完了または切断でポップアップを閉じる。ボンドは保存せず、再接続時は再認証する。

総接続時間に上限は設けない。下位のBLE接続管理には無通信タイムアウトを指定できるが、Geoputerは無制限に設定する。無通信タイムアウトを指定する構成では、有効なGATT操作、NUSデータの受送信、LNSの通知送出で最終通信時刻を更新する。接続維持だけのリンク層通信は無通信時間の計測に含めない。

切断時は購読、NUSの未完電文、転送セッションを破棄し、接続に紐づくファイルを閉じる。BLE転送が有効なら広告を再開する。クライアントは処理完了後に切断でき、応答待ちには有限のタイムアウトを設ける。

## Nordic UART Service

| 特性 | UUID | 方向と操作 |
| --- | --- | --- |
| RX | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` | セントラル → Geoputer。Write / Write Without Response |
| TX | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` | Geoputer → セントラル。Notify |
| TXのCCCD | `0x2902` | セントラルが通知を購読する |

クライアントは要求の送信前にTXを購読する。RXの書き込みとTXの通知は、各方向のバイトストリームの断片を運ぶ。1回の書き込み・通知に含めるデータはネゴシエート済みATT MTUから3バイトを引いた範囲とし、ATT MTU 23でも動作させる。GATT操作の成功は搬送レベルの受理を表し、電文の処理結果はTXから返す。

受信側は到着順に処理する。NUSの受信キューはBLEモードが所有する4 KiBの固定領域とする。電文サイズの上限は上位層で別に管理する。キューが溢れてバイト列を維持できない場合は接続を閉じる。クライアントは基本として1要求ずつ送り、応答完了を待つ。電文の解釈は[NUS電文仕様](nus-protocol.md)に従う。

仕様参照 [NordicのNUS仕様](https://docs.nordicsemi.com/r/bundle/nrf5_sdk_v15.2.0/page/ble_sdk_app_nus_eval.html?contentId=Qui7DG7XT2jDcBhapU9GlA)

## Location and Navigation Service

GeoputerはLocation and Navigation Profile（LNP）のSensor、クライアントはCollectorに当たる。ライブ測位には `LN Feature`（`0x2A6A`、Read）と `Location and Speed`（`0x2A67`、Notify）を用いる。クライアントは機能ビットを読み、Location and Speedを購読する。特性の符号化、フラグ、選んだ機能に伴う条件付き必須特性はBluetooth SIG仕様に従う。

位置通知はGPSタスクが得た測位結果から作る。初期対象は緯度・経度とし、速度・標高・進行方位・GPS由来のUTC時刻を加えるかは実装設計で決める。未測位時は前回値を新しい有効位置として送らず、位置の有効性を標準のフラグとフィールドの有無で示す。GPSはBLEモードの起動時に開始し、時刻確定後も同じ受信タスクを利用する。購読開始時、新しい測位サンプルを取得したとき、または有効な位置を失ったときに通知する。測位待機中は、受信状態が変化しない間も10秒ごとに位置が無効であることを通知する。

仕様参照 [Location and Navigation Service 1.0.1](https://www.bluetooth.com/specifications/specs/location-and-navigation-service-1-0-1/)、[Location and Navigation Profile 1.0.1](https://www.bluetooth.com/specifications/specs/location-and-navigation-profile-1-0-1/)、[Bluetooth Assigned Numbers](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Assigned_Numbers/out/en/index-en.html)
