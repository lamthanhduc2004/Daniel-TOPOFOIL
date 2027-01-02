# Daniel-TOPOFOIL

Bản fork của [CyberFoil](https://github.com/luketanti/CyberFoil) (trình cài NSP/NSZ/XCI/XCZ cho Nintendo Switch), thêm phần cài trực tiếp từ máy chủ FTP. Dự án được làm trên hai máy tính, nên file này giữ bối cảnh chung. Trao đổi với chủ dự án bằng tiếng Việt; mã nguồn, chú thích và commit viết bằng tiếng Anh.

Repo công khai: không ghi địa chỉ máy chủ, tài khoản hay mật khẩu vào bất kỳ file nào. `ftp.json` trên thẻ SD chứa mật khẩu dạng chữ thường.

## Khi đổi máy

- Bắt đầu: `git pull`, rồi đọc mục "Tình trạng" bên dưới và `git log`.
- Kết thúc: cập nhật mục "Tình trạng", commit và push, kể cả khi đang làm dở.
- Chỉ push khi chủ dự án yêu cầu.

Cài lần đầu (Windows):

1. Cài devkitPro với gói `switch-dev` vào `C:\devkitPro`.
2. Trong terminal MSYS2 của devkitPro: `pacman -S --needed gcc make perl curl switch-sdl2 switch-sdl2_gfx switch-sdl2_image switch-sdl2_mixer switch-sdl2_ttf switch-curl switch-mbedtls switch-freetype switch-libzstd switch-lz4 switch-libarchive switch-ntfs-3g switch-lwext4`
3. `git clone -c core.autocrlf=true --recurse-submodules -b feature/ftp-install https://github.com/lamthanhduc2004/Daniel-TOPOFOIL.git`. Thiếu submodule thì chạy `git submodule update --init --recursive`.
4. `git -C include/Plutonium config core.autocrlf true`

devkitPro có bản git riêng, không bật `core.autocrlf` và không dùng đăng nhập GitHub đã lưu. Nếu `git status` báo mọi file bị sửa hoặc push đòi mật khẩu thì đang gọi nhầm bản này; dùng `C:\Program Files\Git\cmd\git.exe`.

## Build và test

Từ PowerShell, trong thư mục dự án (`tools\dev.cmd` gọi `tools/dev.sh` bằng bash của devkitPro; nếu devkitPro nằm chỗ khác thì đặt biến `DEVKITPRO_WINDOWS`):

```powershell
.\tools\dev.cmd test
```

| Lệnh | Việc |
|---|---|
| `build` | Tạo `cyberfoil.nro`; log ở `build/dev/build.log` |
| `test` | Unit test chạy trên máy tính |
| `ftp-test` | FTP client với các máy chủ giả lập trong `tests/ftp_integration` |
| `package TÊN` | Tạo `..\TÊN\switch\CyberFoil\cyberfoil.nro` để chép vào thẻ SD |

Thêm unit test mới thì khai báo ở cả `tools/dev.sh` và `tests/Makefile`. Giao diện chỉ kiểm tra được trên Switch thật.

### Điều khiển Switch từ máy tính

Bản thử (`DEV_REMOTE=1`, file `cyberfoil-dev.nro`) nhận lệnh từ máy tính đã nạp nó, qua mạng LAN. Bản thường không chứa phần này. Mở Sphaira trên Switch (NXlink bật sẵn), rồi:

```powershell
.\tools\dev.cmd switch build
.\tools\dev.cmd switch start ĐỊA_CHỈ_IP_SWITCH
.\tools\dev.cmd switch load then wait 2 then press LEFT then shot build/dev/x.png
```

`start` chỉ cần cho lần đầu, sau đó `load` tự thay bản mới. Danh sách lệnh ở đầu `tools/switch.pl`. Lệnh `log` in từng bước FTP, không có mật khẩu hay địa chỉ.

- Không thử cổng NXlink 28280 bằng kết nối TCP rỗng: Sphaira ngừng nhận.
- Bàn phím hệ thống (ví dụ khi mở Remote mà chưa có địa chỉ) chặn mọi lệnh kể cả `load`; phải bấm B trên Switch.
- Ảnh chụp có thể lộ địa chỉ NAS; chỉ để trong `build/dev`.
- Hỏi chủ dự án trước khi cài hay xoá game.
- Chụp màn hình trước khi bấm A để cài: con trỏ có thể đã bị dời bởi người đang cầm máy.

### Phát hành bản mới

1. Tăng `APP_VERSION` trong `Makefile`, commit và push.
2. Tạo và push tag cùng số phiên bản; nội dung tag là danh sách thay đổi hiện trong app:

```powershell
git tag -a v1.6.0 -m "Nội dung thay đổi"
git push origin v1.6.0
```

GitHub Actions (`topofoil-release.yml`) tự build và đăng bản phát hành. Chỉ phát hành khi chủ dự án yêu cầu. Repo là bản fork nên phải bật Actions một lần trên trang GitHub.

## Cấu trúc phần FTP

| File | Vai trò |
|---|---|
| `source/ui/ftpPage.cpp` | Trang chính: menu bên trái, danh sách game, duyệt, tìm kiếm, chọn file, ảnh bìa, quét ngầm |
| `source/ui/coverGrid.cpp` | Lưới ảnh bìa 6×3; vị trí trong lưới ở `util/grid_position.hpp` |
| `source/ui/ftpInstallPage.cpp` | Màn hình cài: nơi cài, update, DLC, dung lượng |
| `source/util/ftp_bundle.cpp` | Ghép game với bản update mới nhất và DLC; so máy với NAS |
| `source/ftpInstall.cpp` | Chạy hàng chờ cài đặt |
| `source/util/ftp_queue.cpp` | Lưu hàng chờ vào `ftp_queue.txt` trên thẻ SD |
| `source/install/ftp_source.cpp` | Nguồn dữ liệu NSP/XCI từ FTP: một luồng tải, một luồng ghi |
| `source/util/ftp_client.cpp` | Lớp curl: liệt kê thư mục, đọc file theo vị trí |
| `source/util/ftp_transfer.cpp` | Tải tiếp sau khi mất kết nối |
| `source/util/ftp_library.cpp` | Quét, danh sách đã lưu, tìm kiếm |
| `source/util/ftp_listing.cpp` | Đọc kết quả MLSD, LIST và `LIST -R` |
| `source/util/ftp_titles.cpp` | Nhận ra game, bản cập nhật, DLC từ mã trong tên file |

Các file `ftp_listing`, `ftp_titles`, `ftp_transfer`, `ftp_bundle` không phụ thuộc curl và libnx để test được trên máy tính.

## Quyết định và lý do

- **Quét ngầm, không bắt chờ.** FTP không có lệnh tìm kiếm, nên phải đọc danh sách. Thư mục đang hiện luôn tìm được ngay.
- **Tối ưu cho danh sách dài trước.** Trường hợp sử dụng chính là hàng nghìn file nằm chung một thư mục, rất ít thư mục con.
- **Không gọi `SetIcon` cho từng dòng.** Nó mở file mỗi lần; `addRow` sao chép dòng mẫu.
- **Quét dùng 2 kết nối.** Switch mặc định có 3 phiên socket, chừa một phiên để duyệt.
- **Tối đa 20 thư mục con cấp đầu thì xin mỗi cây bằng một lệnh `LIST -R`**, không đọc lại thư mục gốc: NAS có lúc mất 88 giây để đọc 13.000 file. Nhiều hơn thì xin cả cây từ gốc.
- **NAS Synology không đi vào thư mục có `[ ]` trong tên khi `LIST -R`**, mà gửi khối mang tên thư mục cha. Bỏ qua khối đó và đọc lẻ các thư mục ấy.
- **Sau khi đăng nhập chỉ chờ kết nối dữ liệu 5 giây.** Trên mạng thật, sau vài kết nối liên tiếp thì bị chặn vài giây, có thể do router.
- **Danh sách chưa quét xong vẫn được lưu** mỗi phút và hiện ngay lần sau.
- **Giữ bộ đệm mạng mặc định.** Bộ đệm lớn không làm FTP nhanh hơn. Tốc độ tuỳ Wi-Fi: đã đo từ 7,5 (Tinfoil cũng vậy) đến 13,6 MB/s.
- **"Reinstall" tải lại thật, nhưng chỉ thay từng file khi bản mới đã tải xong**, nên huỷ giữa chừng không làm hỏng game. Lựa chọn này không được nhớ.
- **Hàng chờ được lưu sau mỗi thay đổi**, file đang cài vẫn nằm trong đó đến khi xong. Mỗi file nhớ nơi cài và Reinstall của nó. Chỉ lưu cho một máy chủ.
- **Mất kết nối thì thử lại sau 2, 5 và 10 giây, rồi hỏi; không ai trả lời thì 30 giây sau tự thử lại**, để hàng chờ chạy qua đêm không dừng vì router khởi động lại. Không có dữ liệu quá 4 giây thì màn hình cài báo đang chờ. Sau lần nối lại đầu tiên, app chờ máy chủ im lặng tới 45 giây thay vì 20.
- **Kết quả tìm kiếm xếp game trước, rồi update và DLC của nó** (`groupByGame`).
- **Hộp cảnh báo chữ ký NCA có nút "Always install"** (`AskInvalidSignature` trong `install.cpp`, dùng chung cho NSP và XCI): nó tắt luôn "Verify NCA signatures" trong Options, giống mục Unsigned Code của Tinfoil. Con trỏ đứng sẵn ở Cancel. Trang Options đọc lại cài đặt mỗi lần mở (`optionsPage::show`). Lệnh `unsigned` của bản thử giả lập chữ ký sai.
- **Bản thử hỏi cài tiếp hàng chờ khi mở**: chụp màn hình trước khi bấm A, nếu không sẽ cài nhầm file chủ dự án để lại.
- **File lỗi không dừng hàng chờ**; cuối cùng mới hỏi thử lại, giữ lại hay bỏ.
- **New games/Updates/DLC (menu bên trái) dùng chung màn hình với tìm kiếm.** So theo mã và phiên bản trong tên file, nên file không có mã thì không hiện. Game mới xếp theo ngày file trên NAS.
- **Gọi `RestartFrame()` sau khi vẽ khung hình từ trong `onInput`** (hộp thoại, màn hình cài), nếu không khung cũ bị in chồng.
- **Dùng `inst::curl::Start()` và `Stop()` thay cho `curl_global_init`.** Trình nạp homebrew giữ nguyên tiến trình khi đổi app, nên dịch vụ nào không đóng thì bị giữ lại mãi.
- **"Inside XCI" chọn update và DLC nằm chung file XCI/XCZ.** Chỉ biết trong file có gì sau khi mở nó, nên màn hình cài ghi dung lượng "up to". File không chứa game thì luôn cài hết. Lựa chọn được nhớ, và lưu cho từng file trong hàng chờ.
- **Tên hiện trong menu là CYBER-TOPOFOIL** (bản thử thêm chữ DEV), đặt ở `APP_TITLE` trong `Makefile`. Tên file và thư mục `/switch/CyberFoil` giữ nguyên để không mất cài đặt. Trong `romfs/lang` cũng dùng tên mới; "CyberFoil" chỉ còn ở phần Credits và ở tên chế độ máy chủ Remote.
- **App tự cập nhật từ bản phát hành của repo này** (`updateRepo` trong `config.hpp`), không lấy của CyberFoil gốc vì bản đó không có phần FTP. Phần này (`app_update.cpp`) kiểm tra chứng chỉ máy chủ và SHA-256 mà GitHub công bố, khác với các phần tải khác của app. Bản cũ được giữ lại với đuôi `.old`.
- **Nút bấm theo Tinfoil**: A mở/cài, B lùi, + tìm, Y chọn nhiều file, X mở menu, ZL/ZR nhảy trang, − đổi giữa lưới ảnh bìa và danh sách. Màn hình cài chỉ cài khi bấm A ở dòng Install. Hàng chờ: Y bỏ file, + thêm game, B hỏi lại rồi mới dừng. Không dùng logo hay hình của Tinfoil.
- **App mở vào danh sách game khi đã có máy chủ FTP** (`LoadStartPage`), nếu chưa có thì vào lưới các nguồn cũ. Lưới này giờ là "Other sources". Chỉ thoát bằng B ở danh sách Games, có hỏi lại.
- **Mục Games gồm cả file không có mã trong tên**, không gồm update và DLC. File browser hiện đủ mọi file.
- **Số lượng ở menu trái đếm sau khi danh sách đã hiện** (khoảng 0,3 giây). Tên game được nhớ lại sau lần tra đầu (danh sách 5.417 game: 1,3 giây lúc mở app).
- **Danh sách Games đã sắp xếp được giữ lại** (`allGames`) đến khi dữ liệu đổi, vì sắp xếp lại khi đang quét có lúc mất 2,9 giây; giờ quay lại mất 0,07–0,2 giây. Mỗi danh sách nhớ game đang chọn (`lastFocus`).
- **Vào "Other sources" thì dừng quét**, quay lại thì quét tiếp.
- **Các nguồn khác dùng cùng nút**: `GameListHints` đổi ký hiệu trong các câu hướng dẫn đã dịch, nên không phải sửa từng ngôn ngữ.
- **Lưới ảnh bìa là mặc định** cho các danh sách game và kết quả tìm kiếm, lựa chọn được nhớ (`ftpGrid`). File browser luôn là danh sách.
- **Lưới chỉ nạp ảnh đang thấy, mỗi khung hình một ảnh** (khoảng 5 ms), và giữ 72 ảnh gần nhất. Khi hiện lưới thì không dựng các dòng của danh sách.
- **Giữ nút hướng thì cuộn liên tục** ở trang game (`HeldRepeat`), dừng ở hai đầu. Plutonium chỉ nhận lúc vừa bấm.
- **Cảm ứng ở trang game**: chạm game khác thì chọn nó, chạm game đang chọn thì mở, giữ 0,5 giây thì đánh dấu như nút Y, kéo để cuộn (`DragScroll`). Danh sách cuộn từng dòng vì Plutonium không cho đặt dòng đầu. Lệnh `touch` của bản thử giả lập ngón tay.
- **A cài các file đã chọn, nếu có**, nên lựa chọn bị xoá khi bắt đầu cài. File chưa cài được đã nằm trong hàng chờ.
- **Khung quanh dòng đang chọn và ô đánh dấu do `inst::theme::Menu` tự vẽ**, không đổi biểu tượng, nên không phải dựng lại danh sách.
- **Trong bản thử, máy tính đóng kết nối trước, không phải Switch.** Bên đóng trước còn giữ kết nối một lúc; Switch hết chỗ sau khoảng 30 lệnh và từ chối các lệnh tiếp theo.
- **Màu sắc nằm ở một chỗ**: bảng `kBuiltIn` và các hằng bên dưới trong `source/util/theme.cpp`. Các trang vẫn gọi mã màu đỏ cũ của bản gốc (`#170909`, `#FF4D4D`...), và `Palette` đổi sang màu mới, nhờ vậy file theme của người dùng vẫn chạy. Vạch màu dưới thanh tiêu đề nằm trong `background.jpg` (dòng 72–74).
- **Chế độ OLED (nền đen) giờ tắt mặc định** và lưu bằng khoá `oledBlack`. Khoá cũ `oledMode` mặc định là bật nên không cho biết người dùng có chọn nó hay không.
- **Hộp thoại do app tự vẽ** (`source/ui/dialog.cpp`), vì hộp thoại của Plutonium luôn trắng và nhận cả cú chạm đã mở nó. Nhiều lựa chọn quá thì chia cột, vẫn không đủ chỗ thì cuộn. Tham số `expired` làm câu hỏi tự đóng khi không còn ý nghĩa.
- **Luồng nào còn chạy khi thoát sẽ làm app văng** (ví dụ luồng giảm sáng của màn hình cài, máy chủ MTP). Dừng chúng ở cuối `main.cpp`; chưa thử lại trên Switch. Trang MTP đang chờ thì B thoát ngay, không hỏi.
- **Không mở hộp thoại hay việc dài trước khi `IsShown()`**: lúc đó app đang sáng dần, mọi thứ mở ra sẽ tối suốt.
- **Logo tự vẽ** (`logo.png`, 480×93, nguồn ở `tools/art`): nhân vật riêng, không dùng nhân vật của game có thật.
- **Quét dừng khi cài game** để nhường mạng, xong thì chạy tiếp.
- **Ngày sửa thư mục chỉ được tin khi đã cũ hơn 2 ngày**, vì file có thể đang được chép dở. Mỗi 7 ngày quét lại toàn bộ.
- **Dữ liệu tên và ảnh offline không có khoá**, nên phần FTP chỉ dùng nó trên luồng giao diện.
- **`handlingInput` trong `ftpPage`** chặn việc thay danh sách khi hộp thoại đang mở, vì hộp thoại vẫn vẽ khung hình.

## Việt hoá (đang làm)

Cài bản Việt hoá từ NAS thẳng vào thẻ nhớ. Chủ dự án đã chốt (2027-01-02):

- Thứ tự: Việt hoá → Game Port → MOD → CHEAT, xong và thử ổn từng phần.
- Một mục riêng ở menu trái. Không thêm dòng Việt hoá vào màn hình cài game.
- Máy có update mới hơn bản mà gói cần: hỏi từng lần rồi mới gỡ update đó để hạ phiên bản; không gỡ game hay save.
- Game đã có mod cũ: hỏi thay hết hay chép đè; nếu thay thì giữ bản cũ để khôi phục.
- Gói kèm font hệ thống (`0100000000000811`): vẫn cài, cảnh báo riêng và nhắc khởi động lại.

Gói nằm ngay dưới thư mục tên `Viet Hoa`, đa số chỉ có `<mã game>/romfs`, hướng dẫn nằm ở tên file .txt. `source/util/ftp_localization.cpp` quyết định file nào chép vào đâu; danh sách gói lấy từ kết quả quét sẵn có (`Library::folders`) nên không phải quét thêm. Đã đối chiếu với 498 gói thật.

| File | Vai trò |
|---|---|
| `source/util/ftp_localization.cpp` | Tìm gói, quyết định chỗ chép, so update cần với update đang có |
| `source/util/mod_store.cpp` | Chép vào thẻ, cất file cũ, gỡ; không phụ thuộc libnx |
| `source/localizationInstall.cpp` | Tải về thẻ nhớ rồi gọi `mod_store` |
| `source/ui/localizationPage.cpp` | Trang xác nhận: hướng dẫn, cảnh báo, các câu hỏi |
| `source/util/title_update.cpp` | Gỡ update mới hơn bản mà gói cần |

- **Tải hết vào `mods/incoming` rồi mới chuyển vào chỗ thật**, nên huỷ hay mất mạng không đụng đến game. Cần đủ chỗ trống cho cả gói.
- **Mỗi gói là một lớp** trong `/switch/CyberFoil/mods`: danh sách file và những file nó đã thay. Gỡ theo thứ tự nào cũng trả lại đúng trạng thái trước. Đang chuyển mà mất điện thì lần mở sau làm nốt.
- **File đã bị sửa sau khi cài (khác dung lượng) thì không xoá khi gỡ.** Cheat không bị đụng tới.
- **Tải bằng 3 kết nối**: đo 45 file nhỏ mất 26 giây với một kết nối, 11,5 giây với hai, 8,5 giây với ba.
- **Hạ phiên bản**: cài update cũ trước, chép xong gói rồi mới gỡ bản mới hơn.
- **Font của Switch thiếu chữ tiếng Việt** như "ệ"; xem mục "Tiếng Việt trong app". Dấu viết rời sau chữ (tên file từ máy Mac) thì hiện không dấu (`Displayable`).
- **Ngôn ngữ phải chọn trong game được đoán từ ghi chú** (`FindLanguage`) và hiện thành dòng riêng; các ghi chú mâu thuẫn thì không hiện gì. Nội dung file .txt (tối đa 4 file, 16 KB mỗi file) đọc cùng lúc với danh sách file.
- **`romfs_metadata.bin` do Atmosphère tự tạo** mỗi khi mở game có thư mục `romfs`: không tính là mod, không chép từ gói, và xoá theo khi game không còn `romfs`.
- **Không dùng `std::filesystem::remove_all` trên Switch**: nó để lại thư mục. Dùng `DeleteTree` trong `mod_store.cpp`.

Trên Switch đã thử: danh sách, trang xác nhận, cài, gỡ và cài lại gói #BLUD (10 file, 7 MB), mất mạng 15 giây rồi tự tải tiếp, huỷ khi đang tải; đã xem file trên thẻ sau mỗi bước bằng lệnh `card` của bản thử. Chủ dự án đã mở game: chọn tiếng Nhật thì ra chữ Việt (bản dịch thay chỗ một ngôn ngữ khác, mỗi gói mỗi khác). Đã xem cả tìm kiếm, dòng ngôn ngữ và trang đọc hướng dẫn. Chưa thử: game đã có mod, hạ phiên bản, gói có font hệ thống. Lệnh `tree` của bản thử liệt kê mọi file trên NAS (`tree 99 THƯ_MỤC` đọc cả cây bằng một kết nối).

## Tiếng Việt trong app (đang làm)

Tiếng Việt là ngôn ngữ mặc định, đổi được trong Options. Ba bước: (1) phần FTP, Việt hoá, hàng chờ, màn hình cài; (2) Options và thông báo của trang chính; (3) Remote, USB, LAN, MTP, sao lưu save. Cả ba bước đã viết xong. Đã xem trên Switch: bước 1, bước 2, và các trang Other sources, thẻ nhớ, ổ USB (chưa cắm ổ), MTP (chưa nối máy tính). Chưa xem: Remote, LAN, NS-USBloader, sao lưu save, các hộp thoại ít gặp. Còn để tiếng Anh: lỗi cấu trúc file nguồn của Remote ("Custom index ..."), chỉ chủ máy chủ cần.

- **Câu mới viết `Tr("English {0}", {giá_trị})`** và thêm bản dịch vào `texts` trong `romfs/lang/vi.json`; câu tiếng Anh là khoá. Test `translations` báo câu thiếu, thừa, hoặc lệch giá trị và ký hiệu nút. Các ngôn ngữ khác vẫn hiện tiếng Anh ở những câu này.
- **Không dịch nội dung `throw`**: `ClassifyFailure` nhận ra lỗi bằng chữ tiếng Anh. Chỉ dịch lúc hiện ra.
- **Lỗi từ `save_sync`, `cheat_manager`, `lan_discovery_scan`, `remoteInstall`, `offline_db_update`** để tiếng Anh trong code, dịch lúc hiện bằng `Tr(error)`; test `translations` tự tìm các câu đó.
- **Font `Be Vietnam Pro`** (giấy phép OFL, `romfs/fonts`). `font_fallback.cpp` lấy chữ thiếu từ font kia: chữ Nhật từ font của máy, chữ Việt từ font này, nên không phải sửa Plutonium.
- **Khoá cài đặt mới là `language`** (100 là tiếng Việt). Khoá cũ `languageSetting` bằng 99 là mặc định cũ nên chuyển sang tiếng Việt; ngôn ngữ đã tự chọn thì giữ.

## Tình trạng (2027-01-02)

Nhánh làm việc: `feature/ftp-install`, chưa gộp vào `develop`.

### Cần test sau trên Switch

Mở Sphaira, `switch build`, rồi `switch start`. Xong mục nào thì xoá mục đó.

1. **Văng khi khởi động lại lúc trang MTP đang chờ**: vào Other sources → MTP → chọn nơi cài, rồi gọi `switch load`. App phải tự mở lại. Đã sửa bằng `instPage::stopDimming` trong `main.cpp`, chưa thử lại; trước khi sửa thì app văng cả hai lần.
2. Xem tiếng Việt ở các trang: Remote (chưa có địa chỉ thì mở bàn phím hệ thống, chặn lệnh từ máy tính), cài qua mạng LAN, NS-USBloader, sao lưu save.
3. Màn hình đang cài từ thẻ nhớ, ổ USB, USB, LAN, MTP: các câu tiến độ mới dịch. Hỏi chủ dự án trước khi cài.
4. Hộp thoại có quá nhiều lựa chọn thì cuộn được; form sửa Remote; các thông báo lỗi ít gặp.
5. Việt hoá: game đã có mod cũ, hạ phiên bản, gói có font hệ thống. Hai mục sau phải nêu tên gói và hỏi trước.
6. "Kiểm tra chữ ký NCA" trên máy của chủ dự án đang bật do bấm nhầm khi thử (trước đó tắt). Chờ chủ dự án quyết định, không tự đổi.

Đã được xác nhận trên Switch: cài từ FTP; danh sách hiện ngay khi mở trang; quét hết 13.443 file (khoảng 7 phút ở nền); màn hình cài; cài game kèm update và nhiều DLC (file NSP/NSZ riêng) trong một lần; phát hiện rồi cài update và DLC còn thiếu; thêm game vào hàng chờ khi đang cài; huỷ giữa chừng rồi cài tiếp sau khi mở lại app; cài một game nhỏ kèm update vào thẻ SD bằng một lần bấm; cài lại, và huỷ khi đang cài lại; đổi thứ tự hàng chờ, bỏ qua file lỗi, thử lại, cài tiếp sau khi khởi động lại app; ba danh sách New Games/Updates/DLC; cài một file XCI 1,5 GB có game, update và 2 DLC. Ba lựa chọn bỏ bớt update hay DLC mới chỉ chạy bằng `dryrun`.

Cũng đã xác nhận: tự cập nhật từ 1.5.1 lên 1.6.0 qua bản phát hành trên GitHub.

Cũng đã xác nhận: cài game 4,2 GB (một phần dữ liệu 4.269 MB) kèm update 2,4 GB; mất mạng giả lập 10, 30, 60, 65 và 80 giây khi đang cài thì đều tải tiếp được (lần 60 giây cài đến hết, file đủ); huỷ khi đang tải bản cập nhật app. Mất mạng được giả lập bằng lệnh `offline` của bản thử.

Chủ dự án đã tự thử và thấy ổn: bản thường với giao diện mới và cảm ứng bằng tay, tắt Wi-Fi thật khi đang cài, mở game đã cài.

Chưa được xác nhận trên Switch: chạy liên tục nhiều giờ. FTPS chưa được thử ở đâu cả.

Lỗi 2011-0102, chương trình 0100000000000024 (`ssl`), đã gặp hai lần khi bản thử khởi động lại. Mã này là hết bộ nhớ cho các kết nối tới `ssl`; app không đóng chúng khi thoát. Đã sửa (`inst::curl::Stop`) và đo trên Switch: số `free handles at start` của lệnh `ping` không giảm sau mỗi lần `load`; lệnh `leak` cố ý không đóng thì giảm 4. Nếu số này lại giảm dần thì có dịch vụ khác chưa được đóng.

Đã sửa: cài tiếp hàng chờ ngay khi mở app thì đứng mãi ở 0%. `NUM_BUFFER_SEGMENTS` chỉ được đặt sau khi trang đầu chạy xong, nên trước đó bộ đệm ghi không có chỗ nào.

Thêm game bằng nút + khi đang cài không qua màn hình cài, mà dùng lựa chọn update và DLC đã nhớ.

Giao diện mới, mỗi bước thử trên Switch rồi mới làm bước sau:

1. Nút bấm, màn hình cài, khung chọn: xong, có từ 1.6.1.
2. Menu bên trái, mở app vào thẳng danh sách game trên NAS, thoát có hỏi lại, nút của các nguồn khác theo cùng ý nghĩa: xong. Chưa thử trên Switch: cài từ thẻ SD, và các trang USB, LAN, ổ USB, Remote.
3. Lưới ảnh bìa, nút − đổi giữa lưới và danh sách: đã viết xong và thử trên Switch (di chuyển, chọn, nhảy trang, tìm kiếm, mở màn hình cài, thêm vào hàng chờ). Cảm ứng ở lưới, danh sách và menu trái đã thử bằng lệnh `touch` và bằng tay.
4. Màu mới (nền xanh tím, khung bo góc, màu nhấn ngọc và vàng), logo mới, hộp thoại tối: xong, đã xem trên Switch. Chưa xem: các trang USB, LAN, Remote.

Kế hoạch chức năng, làm giống Tinfoil:

1. Đợt 1 (màn hình cài, Reinstall, tốc độ tải và ghi) đã xong.
2. Đợt 2 (hàng chờ: đổi thứ tự, bỏ qua file lỗi và thử lại, nhớ sau khi đóng app) đã xong.
3. Đợt 3 (New Games, New Updates, New DLC) đã xong.
4. Đợt 4 (chọn update và DLC nằm trong file XCI) đã xong. Lệnh `dryrun` của bản thử đọc file rồi dừng trước khi cài.

