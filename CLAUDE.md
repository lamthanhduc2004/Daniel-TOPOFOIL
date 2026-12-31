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

## Cấu trúc phần FTP

| File | Vai trò |
|---|---|
| `source/ui/ftpPage.cpp` | Trang FTP: duyệt, tìm kiếm, chọn file, ảnh bìa, quét ngầm |
| `source/ftpInstall.cpp` | Chạy hàng chờ cài đặt |
| `source/install/ftp_source.cpp` | Nguồn dữ liệu NSP/XCI từ FTP: một luồng tải, một luồng ghi |
| `source/util/ftp_client.cpp` | Lớp curl: liệt kê thư mục, đọc file theo vị trí |
| `source/util/ftp_transfer.cpp` | Tải tiếp sau khi mất kết nối |
| `source/util/ftp_library.cpp` | Quét, danh sách đã lưu, tìm kiếm |
| `source/util/ftp_listing.cpp` | Đọc kết quả MLSD, LIST và `LIST -R` |
| `source/util/ftp_titles.cpp` | Nhận ra game, bản cập nhật, DLC từ mã trong tên file |

Các file `ftp_listing`, `ftp_titles`, `ftp_transfer` không phụ thuộc curl và libnx để test được trên máy tính.

## Quyết định và lý do

- **Quét ngầm, không bắt chờ.** FTP không có lệnh tìm kiếm, nên phải đọc danh sách. Thư mục đang hiện luôn tìm được ngay.
- **Tối ưu cho danh sách dài trước.** Trường hợp sử dụng chính là hàng nghìn file nằm chung một thư mục, rất ít thư mục con.
- **Không gọi `SetIcon` cho từng dòng.** Nó mở file mỗi lần; `addRow` sao chép dòng mẫu.
- **Quét dùng 2 kết nối.** Switch mặc định có 3 phiên socket, chừa một phiên để duyệt.
- **Quét dừng khi cài game** để nhường mạng, xong thì chạy tiếp.
- **Ngày sửa thư mục chỉ được tin khi đã cũ hơn 2 ngày**, vì file có thể đang được chép dở. Mỗi 7 ngày quét lại toàn bộ.
- **Dữ liệu tên và ảnh offline không có khoá**, nên phần FTP chỉ dùng nó trên luồng giao diện.
- **`handlingInput` trong `ftpPage`** chặn việc thay danh sách khi hộp thoại đang mở, vì hộp thoại vẫn vẽ khung hình.

## Tình trạng (2026-12-31)

Nhánh làm việc: `feature/ftp-install`, chưa gộp vào `develop`.

Đã được xác nhận trên Switch: cài từ FTP; game hiện ra và tìm được ngay.

Chưa được xác nhận trên Switch: thêm file vào hàng chờ khi đang cài, file lớn hơn 4 GB, Wi-Fi bị ngắt khi đang cài, cuộn và chọn file trong danh sách dài. FTPS chưa được thử ở đâu cả.

Việc tiếp theo: tối ưu tốc độ tải và hàng chờ cài đặt; chờ yêu cầu cụ thể. Việc nhỏ có thể làm: chỉ vẽ lại dòng vừa chọn thay vì cả danh sách, và dịch chữ trên trang FTP theo ngôn ngữ của app.
