# NUSコントローラ コマンド一覧

[API共通規則とデータ項目](../controller-api.md) · [初版で省ける仕様](scope-review.md)

コマンドの形式は `グループ.操作`。状態を購読する際のトピック名は `gps`、`place`、`logger`、`system`。イベント名は `live.gps`、`live.place`、`live.state` とする。

| グループ | コマンド |
| --- | --- |
| `sys` システム | [info](sys.info.md)、[reboot](sys.reboot.md) |
| `live` 状態取得と通知 | [get](live.get.md)、[sub](live.sub.md)、[unsub](live.unsub.md) |
| `geo` 地名・区域 | [dataset](geo.dataset.md)、[lookup](geo.lookup.md)、[batch](geo.batch.md)、[names](geo.names.md)、[rect](geo.rect.md)、[block](geo.block.md) |
| `log` 記録操作・測位点取得 | [get](log.get.md)、[set](log.set.md)、[point](log.point.md)、[info](log.info.md)、[record](log.record.md) |
| `fs` ファイル | [list](fs.list.md)、[read](fs.read.md)、[mkdir・remove・move・write・cancel](fs.write.md) |
| `cfg` 設定参照 | [get](cfg.get.md) |

JSON例は改行とインデント付きで示す。実際の送信では各JSONを1行にまとめ、末尾にLFを1個付ける。端末が提供する機能や上限は `sys.info` で取得する。
