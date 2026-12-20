# GPSロガーへのBLE・LoRa統合メモリ調査

調査の整理日 2026-12-20。BLE接続画面と、Meshtastic互換のLoRa通信をGPSロガーへ組み込む場合の調査メモ。型サイズは既存ファームのビルドから取得した。統合後のメモリ使用量は設計時点の見積もりで、実機計測は今後の検証に含める。

## 現行ファームのメモリ

2026-12-19のCardputer ADV向けビルド（NUS API 4.1、`a5f8f435+dirty`）のELFから取得したサイズ。各アプリは起動時に、選択したモードの型に必要な内部RAMを一度確保する。下表のアプリサイズには、SDKやドライバーの内部確保と、別途作成されるFreeRTOSタスクのスタックを含めない。

| 対象 | サイズ | 内容 |
| --- | ---: | --- |
| GPSアプリ | 197,024 B | GPS・UI・Storageのオブジェクト、画面別作業域など |
| 独立BLEアプリ | 107,480 B | BLE画面、GPS受信、専用Storage、通信部品など |
| BLE専用Storage | 79,136 B | BLEアプリ内。64 KiBの区域コードキャッシュ、地名検索、ログ保存、SDの管理を含む |
| BLE通信部品 | 25,668 B | BLEアプリ内。GATTサービス、NUS解析・送受信、Adafruit File Transferのオブジェクトのサイズを合計。NimBLE内部の確保は別 |
| GPS Storageの区域コードキャッシュ | 65,536 B | 128×128セルの座標→区域コード検索用 |
| GPS Storageの地図・索引・エクスポート領域 | 98,312 B | 96 KiB級の作業域と管理情報。地図と他の用途を排他利用 |

独立BLEアプリの通信部品の内訳は、`NusRequests` が20,944 B、`NusService` が4,144 B、その他のBLEサービスと制御が580 B。`NusRequests` には約8 KiBのJSON要求領域と8 KiBの転送領域があり、`NusService` には4 KiBの受信リングがある。部品の合計は統合後の追加確保量とは別に扱う。 [現行のモード別メモリ設計](../18_動作モード別メモリ構成設計.md) · [BLEアプリの構成](../../../application/apps/ble/BleApplication.h) · [Storageの地図用領域](../../../application/task/storage/StorageMapMemory.h)

過去のGPS実機試験では、アプリ領域198,336 Bの構成で、空き内部ヒープ28,476 B、最大連続ブロック18,420 Bを記録した。これは2026-12-04の試験版の値。上表のビルドやBLE統合後の空き容量とは分けて扱う。

## GPSロガーにBLE接続画面を追加する場合

GPS受信、時計、SDマウント、開いているログ、書込みリングを既存のGPSロガーに残す。BLEからの記録操作は同じAppへ送り、地名検索、地図データ・ファイルの読出しは同じStorageに依頼する。BLE接続画面の開始や終了をまたいで記録を継続する。 [GPSアプリの構成](../../../application/GpsApplication.h) · [GPS Storageの保有資源](../../../application/task/storage/GpsStorageResources.h)

- **64 KiBの区域コードキャッシュ**はGPSとBLEで共用する。通常の測位を契機に更新し、BLEの任意座標検索では既存キャッシュ範囲内なら利用する。範囲外は個別に検索する。Wordbookキャッシュと読出し用 `FIL` もStorageに集約する。現行のWordbookキャッシュはGPSが2 KiB、BLEが4 KiBで、統合後の容量は決めていない。 [現行の容量定義](../../../application/Config.h)
- **96 KiBの地図用領域**は、地図・索引・エクスポートに加えて、BLE画面中の作業域を型付きで切り替える候補。切替前に地図処理を止め、Storageの作業とUIの借用返却を完了させる。BLE中もAppとStorageは並行するため、NUSの受信・解析領域とStorageが書く転送領域には、それぞれ独立した範囲を割り当てる。 [既存の排他領域と切替](../../../application/task/storage/StorageScreenResources.h)
- **NimBLE用の内部ヒープ**は別に必要。GPS起動時に行う `esp_bt_mem_release(ESP_BT_MODE_BTDM)` は再起動まで取り消せないため、BLE画面に入れる構成では起動時の解放を外す。96 KiBをアプリ内で共用する場合も、SDKの内部確保に必要な容量はシステムヒープに別途残す。BLEの起動前に行うGPSアプリ領域の確保と、接続・転送時のピークの両方を確認する必要がある。 [現行の起動処理](../../../application/main.cpp) · [Espressifのメモリ解放仕様](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/bluetooth/controller_vhci.html)

BLE画面を閉じるときは新規要求を止め、広告停止・切断後にStorageの保留要求と借用を回収する。NimBLEの終了とコールバックの停止を確認してから作業域を地図用に戻す。ペアリング登録はNVSに保持する。現行の `BleStack::stop()` は広告停止と切断までを担当しており、再入場には初期化と終了の処理を整える必要がある。 [現行のBLE停止処理](../../../application/apps/ble/BleStack.cpp)

## Meshtastic互換のLoRa通信を追加する場合

Cardputer ADVとSX1262搭載のCap LoRa-1262を想定。GPSスナップショット、画面、設定はGeoputer側を使う。下表は追加の内部RAMを見積もるための設計予算で、BLEやWi-Fiを同時起動する分は別に計上する。 [Cap LoRa-1262のハードウェア仕様](https://docs.m5stack.com/en/cap/Cap_LoRa-1262)

| 搭載範囲 | 追加RAMの設計予算 | 主な用途 |
| --- | ---: | --- |
| 自機の位置をMeshtastic端末へ送信 | 8〜12 KiB | ドライバー、少数のパケットバッファ、送信状態、専用タスクのスタック |
| 位置の送受信と近隣ノード表示 | 16〜32 KiB | 受信キュー、32台程度のノード表、重複受信の履歴を追加 |
| 上流のMeshtasticノード機能を広く移植 | 64 KiB以上を初期評価の予算とする | ノード表、パケットプール、再送・中継、設定や各種サービス |

確認した上流の設定例では、8 MB FlashのESP32-S3でノード表が200件、構造体のサイズ上限が200 Bなので、表の予算は最大40,000 B（約39 KiB）。送受信・再送用のパケットプールは70枠の設定例があり、1枠に格納できる256 Bのデータ部分だけで17.5 KiB。実際の枠には他のフィールドと管理情報も入る。上流の版やビルド設定で容量は変わるため、これらの数字を移植後の実測とは扱わない。 [上流のノード表設定](https://github.com/meshtastic/firmware/blob/develop/src/mesh/mesh-pb-constants.h) · [送信キュー](https://github.com/meshtastic/firmware/blob/develop/src/mesh/RadioInterface.h) · [パケットプール](https://github.com/meshtastic/firmware/blob/develop/src/mesh/Router.cpp) · [パケット構造](https://github.com/meshtastic/firmware/blob/develop/src/mesh/generated/meshtastic/mesh.pb.h)

地図を表示しながらLoRaを動かす場合は、LoRaのキューとノード表を地図用96 KiBから独立させる。自機の位置通知が目的なら、最初の検討範囲は位置送信に限り、12 KiB以内を目標にする。以前の独自パケット方式と、ここで見積もったMeshtastic互換方式は別の通信案。 [独自LoRa位置ブロードキャスト要件案](../17_LoRa位置ブロードキャスト機能要件案.md)

## 実機で確認する点

1. Bluetooth予約を保持したGPS起動で、アプリの確保、GPSの受信、SDの記録が成立するかを確認する。内部8ビットヒープの空き合計と最大連続ブロックを記録する。
2. LNSとバッテリーサービスでBLE画面への出入りを繰り返す。開始前、初期化直後、接続中、終了・返却後のヒープとタスクのスタック残量を取り、地図を再表示できるか、ログ記録やペアリングが維持されるかを確認する。NUSとファイル転送を載せた段階で転送中のピークも測る。
3. BLEの内部確保に不足が出た場合は、96 KiBを独立した確保にしてBLE中だけヒープに返す案を比較する。BLE終了後に地図用の連続領域を繰り返し確保できることが採用条件になる。
4. LoRaは位置送信のみの構成でメモリを計測する。地図更新、ログ書込み、LoRa送信が重なる場面で残量を確認する。BLE統合版で併用する場合は、BLE接続とLoRa稼働が重なる条件も計測に含める。
