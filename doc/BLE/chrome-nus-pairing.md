# BLEペアリングの検証記録

現行の実装は、登録済み端末の再接続時と「新規ペアリング」受付中に、リンク成立後の本体から `Security Request` を送る。Geoputer RemoteはNUSを購読し、JSON-RPCの `sys.info` でAPIの版と利用可能な機能を取得する。以降は過去の比較試験の記録。 [現行のBLEトランスポート仕様](transport.md#接続と切断)

- LNSとNUSの登録順を入れ替えても、認証前の切断は再現した。元の登録順に戻した状態で、`LN Feature` を経由せずNUSの応答を受け取れた。
- 本体が接続直後に認証を始める呼び出しを外した比較版では、登録を消す前に、Windows版ChromeのPINダイアログからペアリングできた。その後、iPhoneでは双方の古い登録を消して再登録すると、同じ比較方式でFile Gliderから一覧を開けた。

Geoputer Remoteで再試験する際は、端末の探索条件を維持し、GATT接続後にNUSを直接開く。`/sys.info` に正常応答があれば認証済みと判断する。接続が続いていれば `SecurityError` と `NetworkError` を1秒間隔で再試行し、待機時間は最大60秒とする。従来の `LN Feature` による確認もNUSテストページの比較試験から実行できる。 [Web側の接続処理](../../tools/web/webui/app.mjs) · [NUSテストページ](../../tools/web/nus.html)

## 現象

Windows版ChromeでGeoputerに接続し、PIN入力を待たずにNUSを初期化すると、入力を完了する前に本体のPIN表示が消え、広告状態に戻ることがあった。切断を再現した試験では、NUSのサービス取得と通知購読が成功し、最初の `sys.info` 送信で次の例外が返った。

```text
SecurityError: GATT operation not authorized.
```

Cardputer ADV、Geoputerファームウェア `0.2.0`、Windows版Chrome `158.0.8127.108` で検証した。検証日は2026年12月7日（JST）。

## 原因

12月7日の試験版では、本体がBLE接続を受け付けるとPIN認証を開始した。Webページの `device.gatt.connect()` は認証中でも完了する。この試験では、NUSのサービス取得と通知購読まで進んだ時点でも認証が成立しておらず、送信特性への書き込みが拒否された。

旧版のページは送信エラーを受けると `gatt.disconnect()` を呼んでいた。そのため、利用者がPIN入力を完了する前に、ページ自身が接続を終了していた。 [本体の認証開始処理](../../application/apps/ble/BleStack.cpp) · [Web側の送信処理](../../tools/web/nus.mjs)

## 回避方法

Webページは、今回の認証エラーを受けてもGATT接続が生きていれば保持する。利用者に「待機して再試行」と「接続をキャンセル」を提示し、待機を選んだ場合は、失敗から1秒後に同じ接続で操作を再試行する。すでに通知購読が済んでいれば、`/sys.info` の送受信だけをやり直す。試験では `/sys.info` を1回のGATT書き込みで送っている。

PIN入力後に `sys.info` の正常応答が返った時点でNUSを利用可能と判断する。応答成功、切断イベント、利用者のキャンセルのいずれかで再試行を終了する。GATT操作そのものがタイムアウトした場合は再試行を止め、利用者にキャンセルを促す。この手順はNUSを直接利用し、元のファームウェアで動作した。 [テストページの実装](../../tools/web/nus-panel.mjs)

## 実機での確認手順

1. GeoputerをBLEリモートモードにし、別のBLEクライアントが接続していれば切断する。端末が待機画面に戻ったことを確認する。未登録のPCで試験する場合は、本体の「新規ペアリング」を選択する。
2. PCのChromeでNUSテストページを開き、「接続の比較試験」→「NUSをすぐ開く（再試行テスト）」を押す。端末一覧で `Geoputer` を選ぶ。 [テストページの配信手順](../../tools/web/README.md)
3. 送信エラーが出て接続が維持されている場合は、「待機して再試行」を選ぶ。本体に表示された6桁のPINを、WindowsまたはChromeが表示した入力欄に入力する。
4. ログで `/sys.info` が再送され、画面に「NUS応答を確認」が表示されることを確認する。切断された場合は、ログに残った最後の操作、例外名、GATT接続状態を確認する。

## ファーム側の認証開始を変更した比較試験

2026年12月13日〜14日（JST）に、Cardputer ADVでAdafruit File Transfer追加後の挙動を比較した。

- 先に、File Gliderが転送通知の購読前に読むバージョン特性 `ADAF0100…` に、暗号化と認証を要求する設定を加えた。この版では接続直後の `startSecurity()` も残っており、認証完了前に切断する例が続いた。 [Geoputerの特性定義](../../application/apps/ble/FileTransferService.cpp) · [File Gliderの接続処理](https://github.com/adafruit/Glider-for-iOS/blob/ba7b6052e5e035ce195d530338b71fdc3cbb4c46/Glider/AdafruitKit/FileTransfer/BleFileTransferPeripheral.swift#L326-L348)
- 次の比較版では、`onConnect()` での `startSecurity()` を外し、クライアントが認証の必要なGATT特性にアクセスする段階でペアリングするようにした。保存済み登録を削除する前に、Windowsの設定画面で出ていたPIN入力がChromeのダイアログに変わり、そのダイアログからペアリングできた。Chromiumは、未ペアリング端末への保護付きGATTアクセスを機にペアリングを開始し、PIN入力を表示できる。ダイアログの変化はこの経路に切り替わった結果と考えられる。当時のWindows側で、どのGATT操作がきっかけだったかは特定できていない。 [ChromiumのGATT認証処理](https://chromium.googlesource.com/chromium/src/+/main/content/browser/bluetooth/web_bluetooth_service_impl.cc#2324) · [ChromiumのPIN入力処理](https://chromium.googlesource.com/chromium/src/+/main/content/browser/bluetooth/web_bluetooth_pairing_manager_impl.cc#269)
- 同じ比較方式でもiPhoneでは認証前の切断が残った。iPhoneとGeoputerの登録を消した後、nRF Connectでは接続時点でPINが出ず、`ADAF0100…` を読むとPINが出た。入力後、本体ログで `encrypted=1 authenticated=1 bonded=1` を確認した。File Gliderは同じiPhoneの登録で接続し、保存済みログの一覧を開けた。鍵のどちら側に不整合があったかは未確認。

認証開始をクライアントのGATT操作に合わせた変更は、登録削除前にChromeのPIN入力経路が変わったことを説明できる。登録削除の効果は、iPhoneで新しい鍵を作り直せたことに表れている。

## 検証の経緯

当初はLNSのテストページでペアリングでき、NUSのテストページではPIN表示直後に切れた。探索UUID、`optionalServices` の順序、ファームウェアでのGATTサービス登録順を変更しても、NUSの自動接続で失敗が再現した。GATT登録順は元のLNS → NUSに戻した。

PIN入力後に手動でNUSを開く方式で直接接続に成功した。その後、サービス取得・購読時のエラーだけで接続を保持する試験では切断が続いたが、画面ログから、最初の `sys.info` 送信まで進んでいたことが分かった。送信エラー時にも接続を保持するように変更すると、PIN入力後の再試行でNUS応答を確認できた。当初の各試行については、どのGATT操作で失敗したかを特定できるログが残っていない。
