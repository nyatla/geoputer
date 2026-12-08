# `geo.names`

`geo.rect` や `geo.block` で取得した地名コードから、選択中のWordbookで地名を引く。要求は1件から送信できる。上限は `sys.info.limits.lookups` で確認する。対応端末は `geo_names` を返す。

## 要求の引数

| 項目 | 意味 |
| --- | --- |
| `dataset` | 地名コードを取得した地図の `grid.dataset`。省略時は選択中の地図を使う |
| `dataset.id` | データセットの識別名。 `dataset` を指定した場合は必須 |
| `dataset.rev` | 地図の版。 `dataset` を指定した場合は必須 |
| `codes` | 地名コードの配列。正の値はGisWordBookの葉レコード番号に1を足した値。各コードは符号なし32ビット整数 |

## 途中結果の項目

| 項目 | 意味 |
| --- | --- |
| `index` | 要求配列での位置。0始まり |
| `place` | [地名情報](../controller-api.md#地名-place)。 `sequence` は `null`。地図参照と辞書名は項目ごとには返さない |
| `place.status` | 解決できた場合は `ok`。コード0は `out_of_coverage`、Wordbookの範囲外は `not_found` |

入力順に1件ずつ返す。コード0と範囲外のコードでは `names` は空配列で、後続の検索を続ける。重複するコードも入力位置ごとに返す。

## 最終応答の項目

| 項目 | 意味 |
| --- | --- |
| `count` | 途中結果の総数。コード0と範囲外のコードも含む |
| `wordbook` | 使用した辞書の識別名 |

## 送信・応答例

**要求**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "method": "geo.names",
  "params": {
    "dataset": {
      "id": "jp-n03-y2026-1",
      "rev": 3
    },
    "codes": [
      183,
      0
    ]
  }
}
```

**途中結果**

```json
{
  "id": 1,
  "params": {
    "index": 0,
    "place": {
      "status": "ok",
      "sequence": null,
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

**途中結果**

```json
{
  "id": 1,
  "params": {
    "index": 1,
    "place": {
      "status": "out_of_coverage",
      "sequence": null,
      "names": [],
      "code": 0
    }
  }
}
```

**最終応答**

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "count": 2,
    "wordbook": "ja"
  }
}
```

## 主なエラー

| 理由 | 条件 |
| --- | --- |
| `stale_state` | 地図の識別名または版が一致しない。処理中に地図や辞書が切り替わった場合も含む |
| `dataset_unavailable` | データセット未選択、SD抜去、索引または辞書の読出し失敗 |
| `limit_exceeded` | 地名コードの件数が上限を超える |
| `size_limit` | 展開した地名が応答用の作業領域に収まらない |

途中結果を受信した後で最終応答がエラーになった場合、要求全体は失敗扱いとする。

[コマンド一覧](README.md) · [共通規則とデータ項目](../controller-api.md)
