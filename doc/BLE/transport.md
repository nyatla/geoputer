# BLEトランスポート仕様

## 役割とサービス

GeoputerがBLEペリフェラル兼GATTサーバー、スマートフォンやPCがセントラル兼GATTクライアントになる。Geoputerのアプリケーション用GATTサービスは次のとおり。

| サービス | UUID | 用途 |
| --- | --- | --- |
| Nordic UART Service（NUS） | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` | 管理電文とファイル転送 |
| Location and Navigation Service（LNS） | `0x1819` | 現在の測位情報 |
| Adafruit File Transfer | `0xFEBB` | 保存済みログとエクスポートのファイル取得 |
| Battery Service（BAS） | `0x180F` | 本体の電池残量 |

BLEモードは各サービスを同じGATTサーバーに登録・広告する。要求解析の規則は[NUS電文仕様](nus-protocol.md)で定める。

XYZのロールサービス、Ethereumアドレスによる個体識別、NPC名による識別は適用対象外とする。GAPやGATT自体の標準サービスはBLEスタックに従う。

## 広告と探索

BLE転送が有効な間は接続可能広告を行う。広告はGeneral DiscoverableとBR/EDR Not Supportedのフラグ、および登録したサービスのUUIDを含む。スキャンレスポンスにはローカル名 `Geoputer` を載せる。座標やファイル情報は接続後の各サービスを通じて公開する。

NUSは複数製品で使用されるため、NUSのUUIDだけではGeoputerを識別できない。クライアントはローカル名を選択の目安にし、接続後のサービス探索で使用する特性を確認する。

## 接続と切断

同時接続は1件とする。利用者が本体でBLE転送を有効にした状態で接続を受け付ける。クライアントが認証を要する操作を行うと、ペアリングまたは保存済みの鍵による暗号化に進む。認証を要求する入口はNUSのRX書き込み、LNSの `LN Feature` 読み出し、Adafruit File Transferのバージョン読み出し。NUSの電文交換、LNSの位置通知、Adafruitのファイル操作には暗号化・認証済み接続を使用する。初回は本体のポップアップに6桁のパスキーを表示し、接続先で入力する。認証完了または切断でポップアップを閉じる。最大3台のボンドをNimBLEのNVSに保存し、再起動後の接続も保存済みの鍵で認証する。登録済み端末の鍵を再ペアリング要求で置き換えない。新規登録時に保存枠が埋まっている場合は、本体で登録を解除して空きを作る。

総接続時間に上限は設けない。下位のBLE接続管理には無通信タイムアウトを指定できるが、Geoputerは無制限に設定する。無通信タイムアウトを指定する構成では、有効なGATT操作、NUSデータの受送信、LNSの通知送出で最終通信時刻を更新する。接続維持だけのリンク層通信は無通信時間の計測に含めない。

切断やNUS通知の解除を検知したら、NUSの未完電文、ライブ購読、転送セッションを破棄し、接続に紐づくファイルを閉じる。Adafruitも切断や自サービスの通知解除時に転送を破棄する。SD読出しの開始前と分割処理の区切りで接続を確認する。すでに開始した処理単位は完了できる。再接続後は新たにライブ購読を要求する。開始済みのGPS記録と保存は継続する。BLE転送が有効なら広告を再開する。クライアントは処理完了後に切断でき、応答待ちには有限のタイムアウトを設ける。

BLE REMOTE画面で `0` を押し、設定の「Bluetooth」を開く。「接続を切断」で広告に戻り、ペアリング登録は保持する。「登録済み端末」ではアドレスの一覧から対象を選び、確認後にペアリング登録を解除できる。対象が接続中なら切断する。PCやスマートフォン側で登録を削除した場合も、本体側で対応する登録を解除してから再登録する。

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


## Adafruit File Transfer

プロトコルのバージョンは4。バージョン特性は `ADAF0100-4669-6C65-5472-616E73666572`、転送特性は `ADAF0200-4669-6C65-5472-616E73666572`。バージョンの読み出しには暗号化とPIN認証が必要。クライアントはバージョンを読み出せたら転送特性を購読し、Write Without Responseで要求を送る。応答はNotifyで受け取る。要求は直前の応答が終わってから送る。ディレクトリ一覧の固定ヘッダーを通知1回で読むクライアントでは、ATT MTU 31以上が必要。

| 仮想パス | 内容 |
| --- | --- |
| `/` | `logs` と `export` |
| `/logs` | 記録と保存が完了した `.gps.dat` ファイル |
| `/export` | 出力済みの GPX・KML・CSV ファイル |

一覧とファイル取得に対応する。書き込み、削除、ディレクトリ作成、移動には読み取り専用エラー `0x05` を返す。記録中・一時停止中・停止処理中のファイルは取得できない。ファイルの更新日時は端末の設定タイムゾーンでFATの値を解釈し、Unix時刻のナノ秒で返す。日時不明は0とする。

Storageが一覧とファイル読み出しを担当し、ファイル取得はNUSと共用の8 KiB領域で先読みする。転送中は作業領域を占有し、他方のサービスからのSDアクセス要求には処理中のエラーを返す。後続要求のないファイル転送の読み出し資源は15秒で返却する。

仕様参照 [Adafruit BLE File Transfer Protocol](https://docs.circuitpython.org/projects/ble_file_transfer/en/latest/)

## Battery Service

Battery Level（`0x2A19`）は、電池残量を0〜100の1バイトで返す。読み出しと通知はペアリングなしでも利用できる。画面表示と共用の電池サンプルを使用し、有効な値が変わったときに購読中のクライアントへ通知する。初回サンプルの取得前は0を返し、以降に無効な値を受け取った場合は直近の有効値を保持する。

仕様参照 [Bluetooth SIG Battery Service](https://www.bluetooth.com/specifications/specs/battery-service/)
