# データセットのファイル操作

`sys.info.capabilities` に `files_write` がある場合に使える。`fs.write` のバイナリ入力にはAPI 4.3以降が必要。指定するパスはWi-FiとFile Gliderでも使えるSD内の絶対パスとする。データセットは `/geoputer/dataset/<識別名>/` に置く。BLEから変更できるのは使用中でないデータセットと、その直下のファイル。ルート、`/geoputer`、`dataset`、`logs`、`export` は削除・移動できない。BLEからの `logs` と `export` は読み取り専用。

| メソッド | 引数 | 動作 |
| --- | --- | --- |
| `fs.mkdir` | `path` | データセットのディレクトリを作る。同名のディレクトリがあれば成功 |
| `fs.remove` | `path` | ファイルまたはディレクトリを削除。ディレクトリは中身も削除 |
| `fs.move` | `path`, `to` | ファイルまたはディレクトリを移動。同名の移動先がある場合は失敗 |
| `fs.write` | `path`, `offset`, `total`, `binary` | 単一バイナリ電文で受け取った1区間を一時ファイルへ書く。全区間がそろったら正式名へ反映 |
| `fs.cancel` | なし | この接続のアップロードを取り消す |

`offset` は0始まりのバイト位置。0で転送を開始し、次の要求は応答の `offset` を使う。`total` はファイル全体のバイト数で、同じ転送中は固定。ファイルサイズは2 GiB未満。同時にアップロードできるファイルは1つ。

`params.binary.mode` は `"single"` とする。`format` の既定値は `chunk_u16le;file`。要求JSONの終端LFに続けて、長さ付きデータチャンクとゼロ長終端を送る。各チャンクのデータの合計は `sys.info.limits.upload` 以下かつ `total - offset` 以下とする。空ファイルは `total` と `offset` を0にして、ゼロ長終端だけを送る。その他の要求では1バイト以上送る。

本体はゼロ長終端を確認してからStorageに書込みを依頼する。クライアントは応答を受け取ってから次の区間を送る。要求を拒否した場合も、チャンク形式を認識できる間は終端まで読み捨て、その後でエラーを返す。バイナリの境界を確定できない場合は切断する。 [単一バイナリモードのチャンク仕様](../nus-protocol.md#単一モードのチャンク転送)

成功した書き込みは `offset` と `complete` を返す。`complete: true` はファイルを正式名へ反映したことを表す。切断または15秒の無通信で途中データを破棄し、再送は0から始める。ファイルが既存の場合は完了まで元のファイルを残す。ほかの操作の成功応答は `{"ok": true}`。保護対象への変更は `read_only`、転送中の別操作は `busy` を返す。

ファイル単位で確定する。データセットの索引生成・適用は本体のデータセット画面で行う。

## 送信・応答例

```json
{
  "jsonrpc": "2.0",
  "id": 13,
  "method": "fs.write",
  "params": {
    "path": "/geoputer/dataset/test-map/README.md",
    "offset": 0,
    "total": 4,
    "binary": {
      "mode": "single"
    }
  }
}
```

要求は1行にまとめてLFを付け、次の8バイトを続けて送る。データは `map` とLFの4バイト。

```text
04 00 6D 61 70 0A 00 00
```

```json
{
  "jsonrpc": "2.0",
  "id": 13,
  "result": {
    "offset": 4,
    "complete": true
  }
}
```
