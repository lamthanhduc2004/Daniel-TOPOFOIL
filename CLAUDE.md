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
.\tools\dev.cmd switch load then press DOWN DOWN A then wait 2 then shot build/dev/x.png
```

`start` chỉ cần cho lần đầu, sau đó `load` tự thay bản mới. Danh sách lệnh ở đầu `tools/switch.pl`. Lệnh `log` in từng bước FTP, không có mật khẩu hay địa chỉ.

- Không thử cổng NXlink 28280 bằng kết nối TCP rỗng: Sphaira ngừng nhận.
- Ảnh chụp có thể lộ địa chỉ NAS; chỉ để trong `build/dev`.
- Hỏi chủ dự án trước khi cài hay xoá game.

### Phát hành bản mới

1. Tăng `APP_VERSION` trong `Makefile`, commit và push.. Tạo và push tag cùng số phiên bản; nội dung tag là danh sách thay đổi hiện trong app:

```powershell
git tag -a v1.6.0 -m "Nội dung thay đổi"
git push origin v1.6.0
```

GitHub Actions (`topofoil-release.yml`) tự build và đăng bản phát hành. Chỉ phát hành khi chủ dự án yêu cầu. Repo là bản fork nên phải bật Actions một lần trên trang GitHub.

## Cấu trúc phần FTP

| File | Vai trò |
|---|---|
| `source/ui/ftpPage.cpp` | Trang FTP: duyệt, tìm kiếm, chọn file, ảnh bìa, quét ngầm |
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
- **File lỗi không dừng hàng chờ**; cuối cùng mới hỏi thử lại, giữ lại hay bỏ.
- **New Games/Updates/DLC (nút ZL) dùng chung màn hình với tìm kiếm.** So theo mã và phiên bản trong tên file, nên file không có mã thì không hiện. Game mới xếp theo ngày file trên NAS.
- **Gọi `RestartFrame()` sau khi vẽ khung hình từ trong `onInput`** (hộp thoại, màn hình cài), nếu không khung cũ bị in chồng.
- **Dùng `inst::curl::Start()` và `Stop()` thay cho `curl_global_init`.** Trình nạp homebrew giữ nguyên tiến trình khi đổi app, nên dịch vụ nào không đóng thì bị giữ lại mãi.
- **"Inside XCI" chọn update và DLC nằm chung file XCI/XCZ.** Chỉ biết trong file có gì sau khi mở nó, nên màn hình cài ghi dung lượng "up to". File không chứa game thì luôn cài hết. Lựa chọn được nhớ, và lưu cho từng file trong hàng chờ.
- **Tên hiện trong menu là CYBER-TOPOFOIL** (bản thử thêm chữ DEV), đặt ở `APP_TITLE` trong `Makefile`. Tên file và thư mục `/switch/CyberFoil` giữ nguyên để không mất cài đặt. Trong `romfs/lang` cũng dùng tên mới; "CyberFoil" chỉ còn ở phần Credits và ở tên chế độ máy chủ Remote.
- **App tự cập nhật từ bản phát hành của repo này** (`updateRepo` trong `config.hpp`), không lấy của CyberFoil gốc vì bản đó không có phần FTP. Phần này (`app_update.cpp`) kiểm tra chứng chỉ máy chủ và SHA-256 mà GitHub công bố, khác với các phần tải khác của app. Bản cũ được giữ lại với đuôi `.old`.
- **Quét dừng khi cài game** để nhường mạng, xong thì chạy tiếp.
- **Ngày sửa thư mục chỉ được tin khi đã cũ hơn 2 ngày**, vì file có thể đang được chép dở. Mỗi 7 ngày quét lại toàn bộ.
- **Dữ liệu tên và ảnh offline không có khoá**, nên phần FTP chỉ dùng nó trên luồng giao diện.
- **`handlingInput` trong `ftpPage`** chặn việc thay danh sách khi hộp thoại đang mở, vì hộp thoại vẫn vẽ khung hình.

## Tình trạng (2027-01-01)

Nhánh làm việc: `feature/ftp-install`, chưa gộp vào `develop`.

Đã được xác nhận trên Switch: cài từ FTP; danh sách hiện ngay khi mở trang; quét hết 13.443 file (khoảng 7 phút ở nền); màn hình cài; cài một game nhỏ kèm update vào thẻ SD bằng một lần bấm; cài lại, và huỷ khi đang cài lại; đổi thứ tự hàng chờ, bỏ qua file lỗi, thử lại, cài tiếp sau khi khởi động lại app; ba danh sách New Games/Updates/DLC (update và DLC mới chỉ xem bằng lệnh `pretend`, vì máy chưa có game nào cần); cài một file XCI 1,5 GB có game, update và 2 DLC. Ba lựa chọn bỏ bớt update hay DLC mới chỉ chạy bằng `dryrun`.

Cũng đã xác nhận: tự cập nhật từ 1.5.1 lên 1.6.0 qua bản phát hành trên GitHub.

Chưa được xác nhận trên Switch: huỷ khi đang tải bản cập nhật, cài DLC từ file NSP riêng, thêm file vào hàng chờ khi đang cài, file lớn hơn 4 GB, Wi-Fi bị ngắt khi đang cài. FTPS chưa được thử ở đâu cả.

Lỗi 2011-0102, chương trình 0100000000000024 (`ssl`), đã gặp hai lần khi bản thử khởi động lại. Mã này là hết bộ nhớ cho các kết nối tới `ssl`; app không đóng chúng khi thoát. Đã sửa (`inst::curl::Stop`) và đo trên Switch: số `free handles at start` của lệnh `ping` không giảm sau mỗi lần `load`; lệnh `leak` cố ý không đóng thì giảm 4. Nếu số này lại giảm dần thì có dịch vụ khác chưa được đóng.

Kế hoạch, làm giống Tinfoil:

1. Đợt 1 (màn hình cài, Reinstall, tốc độ tải và ghi) đã xong.
2. Đợt 2 (hàng chờ: đổi thứ tự, bỏ qua file lỗi và thử lại, nhớ sau khi đóng app) đã xong.
3. Đợt 3 (New Games, New Updates, New DLC) đã xong.
4. Đợt 4 (chọn update và DLC nằm trong file XCI) đã xong. Lệnh `dryrun` của bản thử đọc file rồi dừng trước khi cài.

Việc nhỏ có thể làm: chỉ vẽ lại dòng vừa chọn thay vì cả danh sách, và dịch chữ trên trang FTP theo ngôn ngữ của app.
