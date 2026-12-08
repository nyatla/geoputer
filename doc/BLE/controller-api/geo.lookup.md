# `geo.lookup`

`lat` と `lon` を指定する。選択中のデータセットと辞書で1点を検索し、`place` を返す。任意座標検索なので `sequence` は `null`。階層名は上位から順に `names` に返し、本体と同じ表示書式を `lines` に反映する。階層名の展開結果が地名検索の作業領域を超える場合は `size_limit` を返す。範囲外なら `status: "out_of_coverage"`、`code: 0`、`names: []` を返す。

## 要求の引数

| 項目 | 意味・単位 |
| --- | --- |
| `lat` | 緯度。度の1千万倍の整数。−900000000〜900000000 |
| `lon` | 経度。度の1千万倍の整数。−1800000000〜1800000000 |

## 応答の項目

| 項目 | 意味・単位 |
| --- | --- |
| `place` | 検索した点の[地名情報](../controller-api.md#地名-place) |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "geo.lookup",
  "params": {
    "lat": 356800000,
    "lon": 1400200000
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "place": {
      "status": "ok",
      "sequence": null,
      "dataset": {
        "id": "jp-n03-y2026-1",
        "rev": 3
      },
      "wordbook": "ja",
      "names": [
        "千葉県",
        "習志野市"
      ],
      "lines": [
        "千葉県",
        "習志野市"
      ],
      "code": 183
    }
  }
}
```

## 主なエラー

未選択、データセット不良、SDの利用不能により検索できない場合。

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "error": {
    "code": -32010,
    "message": "dataset unavailable",
    "data": {
      "reason": "dataset_unavailable"
    }
  }
}
```

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)
