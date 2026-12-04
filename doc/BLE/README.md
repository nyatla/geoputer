# Geoputer BLE通信仕様

GeoputerはBLEペリフェラルとして、管理用の電文とファイル転送をNordic UART Service（NUS）で、現在の測位情報をBluetooth SIGのLocation and Navigation Service（LNS）で提供する。両サービスは同じBLE接続上で利用できる。クライアントは用途に応じて一方だけを使うこともできる。

| 文書 | 規定する範囲 |
| --- | --- |
| [BLEトランスポート仕様](transport.md) | GATTサービス、広告、接続寿命、NUSのバイト搬送、LNSの測位通知 |
| [NUS電文仕様](nus-protocol.md) | テキスト電文の境界、3つの交換モデル、バイナリ転送への切替 |

L2は本書で扱う接続・搬送層を指す。NUS電文はその上位に置く。設計のベースはXYZの `doc/specifications/トランスポート` と `doc/specifications/プロトコル` で、Geoputer向けの取り決めはこのディレクトリに記載する。
