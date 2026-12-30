# WindowsでCOMポートを開いてもCDCが応答しない場合

2026-12-30、Cardputer ADV、Geoputer 0.3.0、Windows版pySerial 3.5で確認した。WindowsからUSBに直接接続し、GPSロガーでCOM3、USBマスストレージでCOM5を使用した。ポート番号は環境によって変わる。

## 症状と対処

ポートを開いて書き込みが完了しても、最初の `/sys.info` に応答がなく、受信が0 Bのままタイムアウトする。COM5では同時にMSCのディスクを正常に読み書きできた。

**ポートを開いた後にDTRとRTSを有効にし、最初の要求を送る前に同じ通信速度を再設定する。** pySerial 3.5のWindows実装では、速度を再設定すると `SetCommState()` で制御線を含むポート設定が再適用される。既にタイムアウトした場合も、同じポートを開いたまま設定を再適用して `/sys.info` で確認できた。

以下はリポジトリ直下から実行する確認例。実機で検証した開閉順序と待ち時間を示す。待ち時間の最小値は未測定。`tools/ui_serial.py` の既存の接続処理にはこの手順を組み込んでいない。

```python
import time
import serial
from tools.ui_serial import read_frame, read_reply

port = serial.Serial(baudrate=115200, timeout=0.08, write_timeout=2)
port.port = "COM3"  # 実際のGeoputerのポートに合わせる
port.dtr = port.rts = False
with port:
    time.sleep(0.10)
    port.dtr = port.rts = True
    port.baudrate = 115200  # 同じ値を代入してポート設定を再適用
    time.sleep(0.12)
    port.write(b"/sys.info\n")
    reply = read_reply(port, b"@KEY ", time.monotonic() + 3)
    print(reply["result"]["mode"])
    port.write(b"/ss\n")
    frame = read_frame(port)  # バイナリと最終応答まで読む
    print(len(frame[-1]))
    port.dtr = False
    time.sleep(0.10)
    port.rts = False
    time.sleep(0.10)
```

## 実機での比較

| 手順 | GPSロガー（COM3） | USBマスストレージ（COM5） |
| --- | --- | --- |
| DTR・RTSを無効にして開き、個別に有効化して `/sys.info` を送る | 0/3成功 | 0/3成功 |
| 同じポートで115200 bpsを再設定し、再度 `/sys.info` を送る | 3/3成功 | 3/3成功 |
| 最初の要求前に再設定し、開く → `/sys.info` → `/ss` → 閉じる、を繰り返す | 6/6成功 | 6/6成功 |

両モードで毎回16,200 Bの画面データと最終応答を取得した。COM3でタイムアウト後にRTSだけを入れ直した場合は0/4成功だった。

## 原因の切り分け

COM5でpySerialのプロパティとWindowsの `GetCommState()` が返すDCB（通信設定）を比較した。

| 観測時点 | pySerialのDTR / RTS | DCBのfDtrControl / fRtsControl | 結果 |
| --- | --- | --- | --- |
| 開いた直後 | 0 / 0 | 0 / 0 | 未送信 |
| 個別に有効化した後 | 1 / 1 | 0 / 0 | 3秒でタイムアウト |
| 115200 bpsを再設定した後 | 1 / 1 | 1 / 1 | セッション開始のLFと応答を受信 |

pySerialの個別操作は `EscapeCommFunction()` を使う。Arduino ESP32の `USBCDC::_onLineState()` はDTR・RTSが両方有効で、ブートローダー移行用の信号列を処理していないときに接続イベントを発行する。Geoputerの [CdcCommandTransport.cpp](../../../application/utils/CdcCommandTransport.cpp) はそのイベントでセッションを有効にし、開始時にLFを送る。

以上から、Windowsでのポート設定手順が初回接続の成否に影響している。DCBはWindows側の設定値であり、USB上の制御信号の実測値ではない。`SET_CONTROL_LINE_STATE` の送信順序と端末内部の状態遷移は未観測で、どの層で接続が成立しなかったかは未確定。

この試験では転送完了後にポートを閉じた。転送途中に閉じて再接続できなくなる現象に同じ対処が有効かは未確認。タイムアウトした書き込みや削除を自動で再送せず、先に対象の状態を確認する。
