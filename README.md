# voiles

voiles 是採明確型別、所有權與借用規則的程式語言。主線可在 Linux x86-64 GNU 上檢查、直譯、測試多檔專案，並產生原生執行檔。編譯工具鏈使用 Rust 宿主及可自舉的 voiles 元件。

## 從主線建置並執行

最初的翻譯器只用 `bootstrap/stage0/primer.c` 和 `parser_ops.def` 編成，專供翻譯 `parser.voil`。後續引導仍需要解析器宿主、執行期和其他原始碼。建置會比對直接讀取來源與使用精簡記號重建的解析器，並用重建結果重新編譯解析器和編譯器入口。請保留完整的原始碼目錄。

Linux 上執行 `sh tools/bootstrap-stage0.sh target/seed-cc`，即可從原始碼與系統 `cc` 建出小型 voiles 種子。產物 `target/seed-cc/voiles` 的 `emit-c` 接受種子子集，可重新編譯 `bootstrap/stage0/parser.voil`；種子子集的一般程式也可直接透過 `build` 或 `pack` 產生原生執行檔，例如 `target/seed-cc/voiles pack main.voil -o ./app`。種子也支援 bool 常值與區域綁定、可變賦值、布林條件與 not／and／or 短路求值，以及無參數 bool 函式的返回與呼叫。來源編譯器也可重新生成兩個 voiles 編譯器來源的 C，重新連結出的編譯器與前一代逐位元組一致。種子支援無參數及單一 int 形參的 int／bool 函式、十進位整數、已初始化的 int 區域宣告及讀取、加減法、整數相等與大小比較及雙臂返回；完整語言仍由下方 CLI 提供。

種子的 C 後端可編譯 `bootstrap/digits.voil` 的整數欄位結構、具名建構與移交。自舉時會重新產生並連結這份數字核心，供來源編譯器解析十進位字面值。執行 `target/seed-cc/compiler build bootstrap/lexer/main.voil -o ./lexer` 可從同目錄的掃描器模組建出獨立詞法器。使用 `./lexer bootstrap/compiler.voil --compact` 輸出省略換行記號的位元組區間。移除 `--compact` 可保留頂層換行。兩種模式若遇到輸出空間不足或讀取端提前關閉管線，詞法器會在標準錯誤顯示「無法寫入輸出」並以 1 結束。請在確認詞法器成功後才使用記號檔。

`target/seed-cc/compiler` 提供種子子集的 `check`、`run`、`test`、`build`、`pack`。例如 `target/seed-cc/compiler run examples/入門/多檔/main.voil` 會輸出 42。run 與 test 以系統 cc 在暫存目錄建置，保留完整整數回傳值。種子從入口目錄解析多個相鄰模組，支援相依模組共用結構宣告、具名別名與單一結構參數的顯式移交。相依模組只初始化一次，循環匯入會列出路徑。不同檔案的同名結構保有各自的型別身分。跨檔同名函式或同類共享值仍受種子全域名稱表限制。直接 await 支援無參數或單一整數參數與整數結果。

種子建置會交付 `lexer`、`compiler`、`voiles`、執行期標頭、Unicode 區間表和十進位、文字執行期原始碼。搬移種子時請保留整個輸出目錄。建置時，兩代編譯器各自重建 `bootstrap/stage0/text_tables.voil`，核對產碼、執行檔和由 `src/grapheme_data.rs` 轉出的 Unicode 區間表。此步驟只讀取資料，無須安裝 Rust。重建編譯器時，`lexer` 產生精簡記號，`compiler` 以 `--tokens` 讀入記號並從原始檔取出詞值。此路徑限自舉使用的單檔子集，允許 `import host`，支援 # 行註解及三引號多行註解，不支援跨檔匯入。記號檔只含分類與位元組位置，需與對應來源一起使用。

種子也可執行 `target/seed-cc/compiler test examples/詞數統計` 或 `target/seed-cc/compiler run examples/詞數統計/main.voil -- examples/詞數統計/sample.txt`。

另可用 `sh tools/bootstrap-cli.sh target/public-cli` 建置免 Rust、免 Python 的 Linux 候選版，再以 `target/public-cli/voiles` 執行上述五個公開命令。搬移時保留整個目錄。命令路由由 `bootstrap/cli/main.voil` 提供，單檔檢查與診斷仍在比對中。

已有同版種子或候選版時，執行 `sh tools/bootstrap-cli.sh --from target/public-cli target/next-cli`，可只用上代的 `compiler`、`lexer` 和本次原始碼重建下一代候選版。輸出目錄須尚未建立。重建不執行初代 C 翻譯器或小型解析器，仍會以系統 cc 連結 C 宿主。執行 `python3 tools/核對編譯器重建.py target/public-cli` 可在隔離目錄逐代驗證。這條路徑只保證目前候選版的建置範圍。

也可以從既有建置入口選用原生候選版。執行 `python3 tools/bootstrap.py --native target/native1` 從原始碼建置，再執行 `python3 tools/bootstrap.py --native --previous target/native1/voiles target/native2` 由前一代重建。這兩步都不需要 rustc。原生候選版必須整個目錄一起移動，勿只複製 voiles。

以下命令從儲存庫根目錄執行，完整 CLI 目前需要系統 cc 與 stable Rust。bootstrap 工具會建立新的輸出目錄。

```sh
python3 tools/bootstrap.py target/dev-cli
cli=./target/dev-cli/voiles
"$cli" check examples/詞數統計/main.voil
"$cli" run examples/詞數統計/main.voil -- examples/詞數統計/sample.txt
"$cli" test examples/詞數統計
```

詞數工具先印出報表 `3`，再由 `run` 顯示 main 返回值 `0`。專案測試會執行目錄裡的 `test.voil`，以完整整數返回值判斷成敗。亦可在專案內直接執行 `voiles test`。[詞數統計範例](examples/詞數統計)

## 建置與交付

```sh
"$cli" build examples/詞數統計/main.voil -o ./word-count
"$cli" pack examples/詞數統計/main.voil -o ./word-count-portable
./word-count-portable examples/詞數統計/sample.txt
```

詞數統計範例使用 GNU C 相容的 cc 和系統連結器建置；公開廣域矩陣的 179 份正例已通過無 rustc 的 build 與 pack，矩陣外尚未移植的組合仍使用 rustc。靜態封裝另需 glibc 靜態函式庫。兩個建置命令都要求使用新的目的檔名。pack 產物可單獨放在相容的 Linux x86-64 機器執行；範例印出詞數並退出 0。一般原生程式以 main 返回值的低八位作為程序退出碼。

## 語言與版本

主線已驗收具名函式引數、控制流程、結構與資源移交、容器、Optional、UTF-8 字素操作、有限 decimal64、格式化、具型別例外與直接 await。單獨傳入 .voil 路徑仍使用舊版單檔靜態檢查入口。公開子集、限制與正反例見 [M7 施工紀錄](AI-build/M7公開語言施工.md)；專案測試及隔離交付見 [M8 驗收](AI-build/M8單語言專案.md)。

已發行的 Linux x86-64 `0.1.0-preview.1` 對應 M6 凍結基線。上面的 M7、M8 範例請使用主線建置版本。[預覽版下載與校驗碼](https://github.com/siyujellyfish/voiles/tree/releases/0.1.0-preview.1/dist) · [預覽版使用說明](release/使用說明.md)

語法與語意以[語言規格](AI-build/語言規格-v0.2.md)為準。動態區間、一般 none 返回、運算、唯讀字串傳參與跨模組結構清單的行為和測試收錄於[公開語言缺口逐批驗收](AI-build/公開語言缺口.md)。歷史階段、設計決策與工程紀錄可從[工程文件索引](AI-build/README.md)查閱。
