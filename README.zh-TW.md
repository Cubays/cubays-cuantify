# Cuantify

[English](README.md) | [简体中文](README.zh-CN.md) | 繁體中文 | [日本語](README.ja.md)

> 譯自英文版 e618bde9，以英文版為準。

附簡短示範的介紹頁（英文）：<https://cubays.github.io/cubays-cuantify/>

音符效果手冊（EN / 简体 / 繁體 / 日本語）：<https://cubays.github.io/cubays-cuantify/effects/>

在長度量化中加入 Cuantify 選項，讓新的 MIDI 音符複製最後碰過的音符的長度、力度或多音符群組。

## 功能

在長度量化下拉選單中選擇 **Quantize Link (Cuantify)**，在 Key Editor 中選取一個音符或調整其長度，再用 Draw 工具點擊空白處：就會出現一個長度和力度都相同的新音符。先選取兩個以上的音符，點一下就會依相對時間和音高蓋印整個群組，且只占一個復原步驟。滑鼠停留時，半透明的虛影會顯示點擊後將插入的內容。

- **長度量化選單**：在 Key Editor、In-Place Editor 和 List Editor 共用的全域長度量化下拉選單中，於 `1/128 .` 之後加入 `Quantize Link (Cuantify)`（中文介面為 `量化鏈接 (Cuantify)`），帶有原生勾選標記並支援滑鼠滾輪切換。Drum Editor 獨立的 *Insert Length* 選單不受影響。收合的工具列方塊在兩種語言下都只顯示 `Cuantify`。
- **單一音符複製**：在 Key、In-Place 或 List Editor 中選取、插入、調整長度（右邊緣、左邊緣、Trim、Info Line 或 List Editor）或編輯力度（Info Line、Ctrl+Shift 拖曳、Velocity Lane 或 List Editor）的音符，其長度和力度會存為模板（包括線性時基和多 Part 的 MIDI 編輯器）。以 Draw、Select+Alt、Paint、Line/Curve 或 Chord 工具插入時（`doubleClickFollows` 開啟時雙擊也算），會沿用該長度（以及依 `velocitySource` 選定的力度）。復原/重做、MIDI 選單功能、Drum Editor 的編輯、Chord 工具插入、Note Expression，以及既不改長度也不改力度的編輯（靜音、移調、音高、通道、移動）都不會取代模板。
- **群組蓋印**：`groupTemplate` 開啟且選取了 `2..256` 個音符時，選取範圍會成為以最早音符為錨點（同時開始時取最低音高）的群組模板。選取超過 256 個音符時，現有模板保持不變，因此不小心按到 `Ctrl+A` 也不會讓介面卡住。以 Draw 或 Select+Alt 點擊時（`doubleClickFollows` 開啟時雙擊也算），整個群組會在一個原生復原步驟內蓋印；會落在 MIDI 音高 `0..127` 之外的音符會被捨棄，所有蓋印的音符最後都保持選取，且群組模板會在 Velocity Lane 等同步檢視之間保留。Cubase 的 **Snap Pitch Editing**（對齊音高編輯）開啟時，群組會在音階內移動（見「跟隨音階」）。Paint、Line/Curve 和 Chord 工具使用群組錨點的長度和力度。
- **拖曳閾值與群組拖曳調整長度**：水平抖動不超過 `dragThresholdPx`（預設 4 px）時保持模板長度。拖過閾值則依 Quantize Link 格線覆寫長度；若是群組蓋印，所有蓋印的音符保持各自的起點，並以相同的差值改變長度（最小 `1/128` = 15 ticks）。垂直改力度的拖曳會保持群組內的相對力度；Alt 改音高的拖曳會保持群組內的音程，Snap Pitch Editing 開啟時則在音階內移動群組（見「跟隨音階」）。
- **對原版安全的儲存**：Cuantify 從不寫入專案或預設值（它以 **Quantize Link** 儲存，因此未安裝 mod 的 Cubase 也能正常開啟你的專案）。Cubase 自身使用長度的功能（*MIDI > Functions > Fixed Lengths*、*Quantize Lengths*、Step Input、List Editor 插入、Project Browser、Score）、*Set Insert Length ...* 快速鍵，以及 CC / Note Expression 曲線工具，一律得到原版 Quantize Link 的行為。
- **尚未碰過任何音符之前**，以及在點擊插入之外（拖曳長度、曲線、快速鍵、儲存），Cuantify 的行為與 Quantize Link 相同，選單名稱即由此而來。

## 安裝

需求：**Cubase Pro 16.0.10**（組建 `16.0.10.208`；正版授權，Cuantify 與 Steinberg 無關聯）以及 Cubays 1.3.0 或更新版本。

1. 開啟 Cubase 的 **Settings > Mods**（或下部區域的 **Mods** 分頁），按一下 **Install .zip**，然後選擇 Cuantify 的 zip。
2. 或將 `cuantify` 資料夾解壓縮到 `%APPDATA%\Cubays\mods\cuantify\`。
3. 重新啟動 Cubase：Cuantify 使用行內掛鉤（`"hotReload": false`），因此啟用、停用或更新都需要重新啟動。

在其他 Cubase 組建上，或任何必要檢查未通過時，此 mod 會保持未啟用，不安裝任何掛鉤。

## 用法

**懸停虛影。** 選擇 Cuantify，並將 **Draw** 工具（或按住 **Alt** 的 **Object Selection** 工具，即 Cubase 的插入手勢）移到 Key Editor 或 In-Place Editor 的空白音符區時，點擊將插入之內容的半透明副本（一個音符或整個群組）會在吸附後的起點和滑鼠所在的音高處跟隨滑鼠，並使用 Cubase 自己的音符顏色（所有 Event Color 模式皆然）。每個副本都帶有 Cubase 會寫在該音符上的音名（`C4`），位置和字型相同，大小規則也相同：真實音符太小而不顯示音名時，虛影也不顯示。會落在 MIDI 音高 `0..127` 之外、或位於已摺疊列中的音符不會顯示。按下滑鼠、指標離開編輯器或停在音符上、換用其他工具，以及 `ghost` 關閉時，虛影都會消失。改用其他長度量化值時，虛影會顯示在該處點擊會插入的那一個普通音符；`ghostOtherValues` 關閉時則消失。使用 Select 工具時按下或放開 Alt，不必移動滑鼠即可顯示或隱藏虛影。Line 和 Paint 工具不顯示虛影。

**跟隨音階。** Cubase 的 Scale Assistant（音階助理）中 **Snap Pitch Editing**（對齊音高編輯）開啟時，蓋印的群組會在音階內移動，方式與 Cubase 自己用上 / 下方向鍵移動選取音符時相同：在 C 大調中，C-E-G 點在 D 上得到 D-F-A，D-F-A 點在 C 上得到 C-E-G。音階用的是 Cubase 自己的（Scale Assistant 或和弦軌），每個音符按自己所在的時間查詢，因此跨越和弦變化的琶音會跟隨各個和弦。虛影顯示相同的音高和音名，Alt 改音高拖曳也會繼續跟隨音階。群組一律從您選取時的音符算起，中間在別處蓋印不會改變結果。點在原來的那一列或相差整八度的列上時，已在音階內的音符保持不變，其餘音符移到音階中最近的音；琴鍵摺疊顯示時，每個音符在這些列上都保持自己的音程。音階給不出音符時（靠近 MIDI 音域兩端），該音符保持原來的音程。Cubase 的這個選項就是唯一的開關：關閉時，以及音高鎖定開啟期間，每個音符都保持自己的音程。

**和弦試聽。** 點擊蓋印群組時，每個與錨點同時開始的蓋印音符都會與錨點一起發聲、一起停止（Cubase 自己的按住和弦試聽，也就是 Ctrl+點擊音符時所用的那種）。它依循 **Acoustic Feedback** 開關。Alt 改音高拖曳和垂直改力度拖曳會以修正後的音高 / 力度重新觸發這些音符。

**音高鎖定。** 在 **Cubays** 類別中（**Settings > Key Commands**；中文介面為 `設置 > 快捷鍵`），為 Cubase 快速鍵命令 **Cuantify - Toggle pitch lock**（中文介面為 `開關音高鎖定`）指定一個按鍵。它沒有預設按鍵；同一個鍵每按一次就切換一次鎖定的開關。要開啟它，長度量化值必須是 Cuantify（取指標下 Key Editor 的值，否則取全域值）且已有模板；否則鎖定保持關閉，指標處會以一行簡短提示說明原因，顯示三秒（指標位於 Key Editor 或 In-Place Editor 上時；記錄檔一律記有原因）。開啟期間，每次點擊插入（Draw 工具、Select 工具 + Alt、`doubleClickFollows` 開啟時的雙擊）都會把新音符放在你最後碰過的音符的音高上，而不是指標下的音高（若是群組：其錨點，即最早的音符；多個同時開始時取最低音高，與蓋印的規則相同），且不需按住任何鍵。對這些音符只改音高的編輯（移動、移調），以及每一次點擊插入（包括 Chord 工具，取插入錨點的最終音高），都會更新該音高；群組保持相對音高；時間仍跟隨指標。懸停虛影會位於鎖定的那一列，旁邊帶一個小掛鎖，記錄檔中每次切換記一行（`pitch lock on (pitch N)` / `pitch lock off`）。除此之外手勢與原版相同：水平拖曳設定長度（遵循拖曳閾值），垂直拖曳改變力度，Shift 保持 Cubase 自己的含義；只有 Alt 無法把拖曳變成音高拖曳，因此沒有任何操作會讓音高偏離鎖定。模板沒有錨點音高時，鎖定會自動關閉，且不會在 Cubase 重新啟動後保留。

**上一個音符組。** 在 **Cubays** 類別中（**Settings > Key Commands**；中文介面為 `設置 > 快捷鍵`），為 Cubase 快速鍵命令 **Cuantify - Previous group**（中文介面為 `上一個音符組`）指定一個按鍵；它沒有預設按鍵。Cuantify 會記住你最近選取過的 8 個音符組（2..256 個音符）。每按一次，更早的一組重新成為模板，到最早的一組之後又從最新的開始；碰過單一音符之後，第一次按鍵會取回在它之前使用的那一組。懸停虛影會立即顯示這一組，它的行為與剛選取時相同（蓋印、音階、力度、音高鎖定），即使它來自的音符已經不在。逐一點選音符，或用持續擴大的框選，只算一組；再次選取清單中已有的組會把它移到最前面；修改組內音符的長度或力度會更新這一組；蓋印不會新增項目。按鍵永遠不會改變清單順序。它需要長度量化為 Cuantify；否則，或沒有其他組可切換時，指標處會用一行短字說明原因。清單從不儲存，切換到另一個專案或關閉專案時清空。

**依音高框選。** 在 Key Editor 中，再按一次已選取的 **Range Selection** 工具（範圍選擇工具）按鈕，會開啟 Cubase 自己的選項選單：**All Pitches**（預設，與原版 Cubase 相同）或 **Only the Pitches in the Box**（中文介面為 `所有音高` / `只选框内的音高`）。工具已選取時再按一次它的快速鍵，會切換到下一個選單項目，和 Cubase 的選擇工具一樣。選擇後者時，拖曳只會選取框內的音高列。之後按住 **Shift** 點擊或拖曳可以修正範圍：在範圍的時間內，按在範圍裡沒有的列上會加入這些列，指標越過開始或結尾時，那一邊會向外擴展；按在範圍裡已有的列上會去掉這些列，開始和結尾不變。按在開始之前或結尾之後，會加入這些列，而且那一邊會一直跟著指標，直到放開按鈕，向外向內都可以，與 Cubase 相同，所以也能把範圍縮短。所有列都去掉後，或把一邊放開在另一邊上時，就沒有範圍了。選擇 **All Pitches** 時，在範圍內按住 **Shift** 同樣可以去掉列，也可以加回來，如此便能重複一個樂句而不帶其中某個音高；在範圍外，**Shift** 與 Cubase 原本相同。新畫的範圍又包含所有音高；在選單裡再選一次 **All Pitches**，目前的範圍也會恢復為包含所有音高。範圍限定了音高時，複製、剪下、刪除、重複、移動、Alt 拖曳複製、裁剪、剪下時間、刪除時間和插入靜音只會更動顯示為選取的音符；三個時間命令還會照常移動同一列上後面的音符。其他音高上的音符留在原處。開啟 **Display Lyrics**（顯示歌詞）時，歌詞會跟隨它所顯示的那個音符。如此便能連同結尾的休止一起重複一個樂句，而不帶上它上下的音符。復原或重做把範圍放回原處時（重複或移動之後），當時的列也一起還原；對於刪除等其他編輯，Cubase 會讓範圍維持現狀。換用其他工具期間，列會保留。鍵盤摺疊時，隱藏的音高不會被選取。**Full Vertical** 開啟時，包含所有音高。以其他方式建立的範圍（定位點、命令）也包含所有音高；但如果它的開始或結尾與之前的範圍相同，音高列會保留。這個選擇對所有 Key Editor 生效，不要求長度量化選擇 Cuantify，也不會寫入專案。

**對這種範圍使用 MIDI 功能。** 量化（包括重設量化、凍結量化、量化長度和量化結尾）、移調、力度、固定力度、固定長度、凍結 MIDI 長度、Legato、刪除音符、刪除重疊、限制複音數、反轉、鏡像、Map to Chord Track、O-Note Conversion，以及 Logical Editor 預設，同樣只更動顯示為選取的音符。如果某個功能改變了音高，範圍會跟著它的音符走：改為只包含這些音符現在所在的列（原本只去掉幾個音高的範圍也是如此），因此可以接著再移調或量化。原本就在這些列上的音符，從此也屬於這個範圍。復原和重做會還原對應的列。

**音符效果。** 在 Key Editor 中框出範圍或選取音符，再按下您指派給 Cubase 快速鍵指令 **Cuantify - Note Effects**（中文介面為 `音符效果`，在 **Cubays** 分類中，沒有預設按鍵）的按鍵，框旁邊就會出現一個彈出視窗，可在其中由上而下串聯 **1 到 4 個即時音符效果**（完整說明見[音符效果手冊](https://cubays.github.io/cubays-cuantify/effects/zh-TW.html)）。新音符以殘影顯示在編輯器裡，隨每個數值變化；被它們取代的音符這段期間會隱藏。

- **效果鏈與效果**：從單張卡片開始，透過 **+ Add effect** 垂直堆疊最多 4 張卡片（節奏、旋律與變化三類），每張卡片都能單獨旁通、上移/下移、摺疊、移除，並就地展開自訂步進格或手繪曲線。底部的 **Feel**（`Timing`、`Length var`、`Velocity var`）與隨機骰子在整條效果鏈末端統一套用一次。
- **預設與複製/貼上**：**Preset** 選單可儲存、更新、重新命名與刪除命名預設（完整內嵌自訂步進格與手繪曲線），並在關閉時自動記住上一次的效果鏈。工具列、單張卡片與 16 步格線分頁列皆提供複製/貼上按鈕。
- **數值**：在數值上轉動滾輪、左右拖曳，或按一下開啟清單；也可以用方向鍵（左右選擇，上下調整）。
- **試聽**：Cubase 播放時，音符就在 part 裡，每次調整都能聽到；停止後會再取出來。Loop 按鈕循環播放這個框；再按一次或停止後，定位點、Cycle 和播放狀態恢復原樣。
- **Enter** 或 **Apply** 寫成音符，只佔一個復原步驟（**Save group** 可存為音符群組模板）。**Esc** 或指令的按鍵關閉彈出視窗，part 保持原樣。其他按鍵仍歸 Cubase。
- 試聽時如果編輯了別的內容，音符會留下，彈出視窗關閉。錄音時不寫入任何內容。

## 設定

Settings > Mods > Cuantify（儲存於 `%APPDATA%\Cubays\settings\cuantify.json`）。變更約在四分之一秒內生效，不需重新啟動。

| 設定 | 鍵名 | 預設值 | 作用 |
|---|---|---|---|
| 力度來源 | `velocitySource` | `latest` | 新音符力度的來源。`latest`：最近一次操作優先（為音符設定力度或選取音符，模板優先；變更工具列的 Insert Velocity 方塊，則該方塊優先）。`template`：一律使用模板的力度。`toolbar`：一律使用工具列的 Insert Velocity 方塊。舊的 `copyVelocity=false` 會讀作 `toolbar`。絕不會更動該方塊本身。 |
| 懸停預覽虛影 | `ghost` | 開 | 懸停虛影（見上文）。 |
| 多選記為模板 | `groupTemplate` | 開 | 選取兩個以上的音符時，將其記為可蓋印的群組模板。 |
| 其它長度量化也顯示虛影 | `ghostOtherValues` | 開 | 長度量化為其他任何值（Quantize Link、1/16、三連音、附點 ...）時也顯示懸停虛影：一個音符，使用 Cubase 自己在該位置對該值的插入長度、工具列的 Insert Velocity 和 Cubase 的音符顏色；沒有模板、群組或音高鎖定。`ghost` 仍是總開關。 |
| 雙擊插入音符也跟隨 Cuantify | `doubleClickFollows` | 關 | 關閉時，雙擊插入（Select 工具點在空白處，不按 Alt）完全是原版行為（Quantize Link 長度、工具列力度、單一音符、無音高鎖定、無和弦試聽），新音符與任何插入的音符一樣成為模板。開啟時會像 Draw 點擊一樣跟隨 Cuantify。Draw 工具和 Select + Alt 一律跟隨。 |
| 繪製拖拽閾值（像素） | `dragThresholdPx` | `4` | Draw/Chord 拖曳覆寫模板長度之前的水平像素死區（`0`..`16`）；`0` 表示停用。 |

此 mod 也會在同一個檔案中保留兩個不是使用者設定的項目：`selected` 記住長度量化是否選了 Cuantify，並在啟動和切換專案時還原；`rangeBoxOnly` 是 Range Selection 工具選單中的選擇。

## 限制

- 僅支援 Cubase Pro 16.0.10（`16.0.10.208`）。
- 啟用、停用或更新此 mod 需要重新啟動 Cubase。
- 不涵蓋 Drum Editor（*Insert Length*）。
- 對限定音高的範圍，有些功能仍與 Cubase 相同，也會更動其他音高上的音符：Delete Doubles、踏板轉音符長度、Note Expression 相關功能、控制器相關功能，以及需要整個片段的功能（Dissolve Part、Repeat Loop、Bounce、Merge Tempo）。Legato 仍以下一個音符（不論音高）為終點。力度功能中的壓縮/擴展以所選音符的平均力度為中心，不會再把它們移向整個片段的平均值。In-Place Editor、Drum Editor 和 List Editor 仍使用原版的 Range Selection 工具。
- 範圍限定了音高時，在控制器通道裡、範圍的開始之前或結尾之後按住 **Shift** 點擊或拖曳，會得到包含所有音高的範圍。請改為在音符區域裡操作。
- 同一個片段同時在獨立視窗和 Lower Zone 開啟時，MIDI 功能可能會更動另一個編輯器中範圍裡的音符。請先點擊想用的那個編輯器；如果改錯了，復原即可。
- 群組模板上限為 256 個音符；更大的選取範圍會讓目前的模板保持不變。
- **上一個音符組**只保留目前專案的組：在開啟的專案之間切換會清空清單。
- 若 Cubays 核心不支援快速鍵命令，音高鎖定與上一個音符組都無法使用。

如果其中某一項造成你的不便，請[提出 issue](https://github.com/Cubays/cubays-cuantify/issues)。歡迎以 pull request 提交修正；需要提交什麼，請見[貢獻指南](https://github.com/Cubays/cubays/blob/main/CONTRIBUTING.md)。

## 更新記錄

請見 [CHANGELOG.md](CHANGELOG.md)。
