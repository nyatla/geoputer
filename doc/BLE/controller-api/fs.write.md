# データセットのファイル操作

`sys.info.capabilities` に `files_write` がある場合に使える。指定するパスはWi-FiとFile Gliderでも使えるSD内の絶対パスとする。データセットは `/geoputer/dataset/<識別名>/` に置く。BLEから変更できるのは使用中でないデータセットと、その直下のファイル。ルート、`/geoputer`、`dataset`、`logs`、`export` は削除・移動できない。BLEからの `logs` と `export` は読み取り専用。

| メソッド | 引数 | 動作 |
| --- | --- | --- |
| `fs.mkdir` | `path` | データセットのディレクトリを作る。同名のディレクトリがあれば成功 |
| `fs.remove` | `path` | ファイルまたはディレクトリを削除。ディレクトリは中身も削除 |
| `fs.move` | `path`, `to` | ファイルまたはディレクトリを移動。同名の移動先がある場合は失敗 |
| `fs.write` | `path`, `offset`, `total`, `data` | Base64で指定した1区間を一時ファイルへ書く。全区間がそろったら正式名へ反映 |
| `fs.cancel` | なし | この接続のアップロードを取り消す |

`offset` は0始まりのバイト位置。0で転送を開始し、次の要求は応答の `offset` を使う。`total` はファイル全体のバイト数で、同じ転送中は固定。ファイルサイズは2 GiB未満。1回のデータ量は復号後で `sys.info.limits.upload` バイトまで。空ファイルでは `total` と `offset` を0にして `data` を空文字列にする。同時にアップロードできるファイルは1つ。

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
    "data": "bWFwCg=="
  }
}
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
