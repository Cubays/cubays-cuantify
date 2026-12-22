# Cuantify

[English](README.md) | [简体中文](README.zh-CN.md) | [繁體中文](README.zh-TW.md) | 日本語

> 英語版 5ef5b33 からの翻訳です。内容に相違がある場合は英語版が優先されます。

短いデモ付きの紹介ページ（英語）：<https://cubays.github.io/cubays-cuantify/>

Length Quantize に Cuantify オプションを追加し、新しい MIDI ノートが最後に触れたノートの長さ、ベロシティ、または複数ノートのグループをコピーするようにします。

## 機能

Length Quantize のドロップダウンで **Quantize Link (Cuantify)** を選び、Key Editor でノートを選択またはサイズ変更してから、Draw ツールで空いている場所をクリックします。同じ長さとベロシティの新しいノートが入力されます。先に 2 つ以上のノートを選択しておくと、1 回のクリックでグループ全体が相対的なタイミングと音程のまま、1 つの Undo ステップでスタンプされます。ホバー中は、クリックで入力される内容が半透明のゴーストで表示されます。

- **Length Quantize メニュー**：Key Editor、In-Place Editor、List Editor で共通のグローバルな Length Quantize ドロップダウンで、`1/128 .` の後に `Quantize Link (Cuantify)`（中国語 UI では `量化链接 (Cuantify)`）を追加します（ネイティブのチェックマークとマウスホイールでの切り替えに対応）。Drum Editor の独立した *Insert Length* メニューには手を加えません。閉じた状態のツールバーのボックスには、どちらの言語でも単に `Cuantify` と表示されます。
- **単一ノートのコピー**：Key Editor、In-Place Editor、List Editor でノートを選択、入力、サイズ変更（右端、左端、Trim、Info Line、List Editor）、またはベロシティを編集（Info Line、Ctrl+Shift ドラッグ、Velocity Lane、List Editor）すると、その長さとベロシティがテンプレートとして保存されます（リニアタイムベースや複数パートの MIDI エディターも含みます）。Draw、Select+Alt、Paint、Line/Curve、Chord ツールでの入力（`doubleClickFollows` がオンのときはダブルクリックでの入力も）では、その長さ（と `velocitySource` で選ばれたベロシティ）が再利用されます。Undo/Redo、MIDI メニューの機能、Drum Editor での編集、Chord ツールでの入力、Note Expression、および長さもベロシティも変えない編集（ミュート、トランスポーズ、音程、チャンネル、移動）がテンプレートを置き換えることはありません。
- **グループスタンプ**：`groupTemplate` がオンで `2..256` 個のノートを選択していると、その選択が、最も早いノート（同時なら最も低い音程）をアンカーとするグループテンプレートになります。256 個を超えるノートを選択した場合は既存のテンプレートが変わらないため、うっかり `Ctrl+A` を押しても UI が固まることはありません。Draw または Select+Alt でクリックすると（`doubleClickFollows` がオンのときはダブルクリックでも）、グループが Cubase ネイティブの 1 つの Undo ステップでスタンプされます。MIDI 音程 `0..127` の範囲外になるノートは除外され、スタンプされたノートはすべて選択された状態になり、グループテンプレートは Velocity Lane など同期したビューをまたいで保持されます。Paint、Line/Curve、Chord ツールでは、グループのアンカーの長さとベロシティが使われます。
- **ドラッグのしきい値とグループのドラッグリサイズ**：`dragThresholdPx`（既定値 4 px）までの水平方向のぶれでは、テンプレートの長さが保たれます。それを超えてドラッグすると、Quantize Link のグリッドで長さが上書きされます。グループスタンプでは、スタンプされたすべてのノートが開始位置を保ったまま、同じ差分だけ長さを変えます（最小 `1/128` = 15 ティック）。Alt による音程ドラッグと垂直方向のベロシティドラッグでは、グループの相対的な音程とベロシティが保たれます。
- **標準の Cubase でも安全な保存**：Cuantify がプロジェクトや既定値に書き込まれることはありません（**Quantize Link** として保存されるため、Mod を入れていない Cubase でもプロジェクトを問題なく開けます）。Cubase 自体の長さを使う機能（*MIDI > Functions > Fixed Lengths*、*Quantize Lengths*、Step Input、List Editor での入力、Project Browser、Score）、*Set Insert Length ...* キーコマンド、CC / Note Expression のカーブツールは、常に標準の Quantize Link の動作になります。
- **まだどのノートにも触れていないとき**、およびクリック入力以外（ドラッグでの長さ、カーブ、キーコマンド、保存）では、Cuantify は Quantize Link として動作します。メニュー名はそのためです。

## インストール

必要環境：**Cubase Pro 16.0.10**（ビルド `16.0.10.208`。正規ライセンス版。Cuantify は Steinberg とは無関係です）と Cubays 1.2.0 以降。

1. Cubase の **Settings > Mods**（または Lower Zone の **Mods** タブ）を開いて **Install .zip** をクリックし、Cuantify の zip を選びます。
2. または、`cuantify` フォルダーを `%APPDATA%\Cubays\mods\cuantify\` に展開します。
3. Cubase を再起動します。Cuantify はインラインフックを使う（`"hotReload": false`）ため、有効化、無効化、更新には再起動が必要です。

ほかの Cubase ビルドの場合や、必要なチェックに失敗した場合、Mod は無効のままで、フックを一切インストールしません。

## 使い方

**ホバーゴースト。** Cuantify を選択し、**Draw** ツール（または **Alt** を押した **Object Selection** ツール。Cubase の入力操作です）を Key Editor や In-Place Editor の空いているノート領域に置くと、クリックで入力される内容（1 つのノート、またはグループ全体）の半透明のコピーが、スナップした開始位置とポインター位置の音程でマウスに追従します。色は Cubase 自体のノートの色です（どの Event Color モードでも）。それぞれのコピーには、Cubase がそのノートに書く音名（`C4`）が、同じ位置とフォント、同じサイズの条件で表示されます。実際のノートが小さすぎて音名が出ないときは、ゴーストにも出ません。MIDI 音程 `0..127` の範囲外になるノートや、折りたたまれて隠れた行のノートは表示されません。ゴーストは、マウスボタンを押したとき、ポインターがエディターから出たときやノートの上にあるとき、別のツールにしたとき、`ghost` がオフのときに消えます。Length Quantize を別の値にすると、その場所のクリックで入力される標準のノート 1 つを表示し、`ghostOtherValues` がオフなら消えます。Select ツールで Alt を押す／離すと、マウスを動かさなくても表示／非表示が切り替わります。Line ツールと Paint ツールではゴーストは表示されません。

**和音の試聴。** クリックでグループをスタンプすると、アンカーと同時に始まるスタンプされたノートがすべてアンカーと一緒に鳴り、一緒に止まります（ノートを Ctrl+クリックしたときと同じ、Cubase 自体の和音を保持した試聴です）。**Acoustic Feedback** スイッチに従います。Alt での音程ドラッグや垂直方向のベロシティドラッグでは、それらのノートが補正後の音程／ベロシティで再発音されます。

**音程ロック。** **Cubays** カテゴリーにある Cubase のキーコマンド **Cuantify - Toggle pitch lock**（中国語 UI では `开关音高锁定`）にキーを割り当てます（**Settings > Key Commands**。中国語 UI では `设置 > 快捷键`）。既定のキーはありません。同じキーで、1 回押すごとにロックのオン／オフが切り替わります。オンにするには、Length Quantize の値（ポインターの下にある Key Editor の値、なければグローバルな値）が Cuantify であり、かつテンプレートがあることが必要です。そうでない場合、ロックはオフのままで、ポインターの位置に理由が 1 行、3 秒間表示されます（Key Editor または In-Place Editor の上にあるとき。ログには常に理由が残ります）。オンの間は、すべてのクリック入力（Draw ツール、Select ツール + Alt、`doubleClickFollows` がオンのときのダブルクリック）で、新しいノートがポインターの下の音程ではなく、最後に触れたノートの音程に置かれます（グループの場合は、スタンプと同じくアンカー、つまり最も早いノートで、複数が同時に始まるときは最も低い音程）。キーを押し続ける必要はありません。それらのノートの音程だけの編集（移動、トランスポーズ）と、Chord ツールを含むすべてのクリック入力（入力されたアンカーの最終的な音程）によって、その音程が更新されます。グループは相対的な音程を保ち、タイミングは引き続きポインターに従います。ホバーゴーストはロックされた行に、小さな南京錠を横に添えて表示され、ログには切り替えごとに 1 行が出ます（`pitch lock on (pitch N)` / `pitch lock off`）。それ以外の操作は標準どおりです。水平ドラッグで長さを設定し（ドラッグのしきい値あり）、垂直ドラッグでベロシティを変え、Shift は Cubase 本来の意味のままです。ただし Alt でドラッグを音程ドラッグに変えることだけはできないため、ロックから音程がずれることはありません。テンプレートにアンカーの音程がないとロックは自動的にオフになり、Cubase の再起動をまたいで保存されることもありません。

## 設定

Settings > Mods > Cuantify（保存先は `%APPDATA%\Cubays\settings\cuantify.json`）。変更は 0.25 秒以内に反映され、再起動は不要です。

| 設定 | キー | 既定値 | 効果 |
|---|---|---|---|
| Velocity source | `velocitySource` | `latest` | 新しいノートのベロシティをどこから取るか。`latest`：最後の操作が優先されます（ノートにベロシティを与える、またはノートを選択するとテンプレートが優先になり、ツールバーの Insert Velocity ボックスを変更するとボックスが優先になります）。`template`：常にテンプレートのベロシティ。`toolbar`：常にツールバーの Insert Velocity ボックス。古い `copyVelocity=false` は `toolbar` として読み込まれます。ボックス自体の値は変更しません。 |
| Hover ghost preview | `ghost` | オン | ホバーゴースト（上記参照）。 |
| Multi-select sets template | `groupTemplate` | オン | 2 つ以上のノートを選択すると、スタンプできるグループテンプレートとして取り込みます。 |
| Ghost for other Length Quantize values | `ghostOtherValues` | オン | Length Quantize がほかの値（Quantize Link、1/16、3 連符、付点 ...）のときもホバーゴーストを表示します。その値とその位置での Cubase 自体の入力長を持つ 1 つのノートを、ツールバーの Insert Velocity と Cubase のノートの色で表示します。テンプレート、グループ、音程ロックはありません。`ghost` が引き続きマスタースイッチです。 |
| Double-click inserts follow Cuantify | `doubleClickFollows` | オフ | オフ：ダブルクリックでの入力（Select ツールで空いている場所、Alt なし）は完全に標準どおりで（Quantize Link の長さ、ツールバーのベロシティ、単一ノート、音程ロックなし、和音の試聴なし）、新しいノートはほかの入力ノートと同じくテンプレートになります。オン：Draw でのクリックと同じく Cuantify に従います。Draw ツールと Select + Alt は常に従います。 |
| Draw drag threshold (px) | `dragThresholdPx` | `4` | Draw/Chord のドラッグがテンプレートの長さを上書きするまでの、水平方向のピクセル単位の不感帯（`0`..`16`）。`0` で無効になります。 |

この Mod は同じファイルに `selected` という項目も保存します（ユーザー設定ではありません）。Length Quantize で Cuantify が選ばれていたかどうかを記憶し、起動時とプロジェクトの切り替え時に復元します。

## 制限事項

- 対応しているのは Cubase Pro 16.0.10（`16.0.10.208`）だけです。
- Mod の有効化、無効化、更新には Cubase の再起動が必要です。
- Drum Editor（*Insert Length*）には対応していません。
- グループテンプレートは 256 ノートまでです。それより大きい選択では、現在のテンプレートは変わりません。
- Cubays コアにキーコマンドのサポートがない場合、音程ロックは切り替えられません。

## 変更履歴

[CHANGELOG.md](CHANGELOG.md) を参照してください。
