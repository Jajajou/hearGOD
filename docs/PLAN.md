# hearGOD: việc cần làm

Xem ngày 2026-12-30, trên mã của `5f8edb9` cộng hai file đang sửa dở (`MainComponent.cpp`, `MainComponent_device.cpp`).
Mỗi mục ghi rõ mức chắc chắn: **đo** (có số), **đọc mã** (chắc theo mã, chưa thử), **đoán**.

## Số đo gốc (để so sau khi sửa)

| Việc | Số | Cách đo |
|---|---|---|
| CPU cả app, cửa sổ mở, đang phát Atmos | 37-45 % một nhân | `check.sh cpu` |
| Trong đó luồng vẽ giao diện | 36,9 % lúc cả app khoảng 40 % | dòng đầu của `check.sh cpu` |
| Phần tính âm thanh, 16 kênh | 0,9-3 % một nhân | `check.sh probe` |
| Mở file ARI `dtf_nh1230` / FABIAN | 0,1-0,3 s / 13,8 s | `check.sh probe` |
| Test | 86/86 đạt, app build được | macOS 27.2 |

`check.sh` nằm ở `.agents/skills/nghe-thu/`.

## Thứ tự nên làm

### 1. Kênh loa đặt sai chỗ (đã xong — #4, PR #17)

**Đo.** macOS báo thứ tự kênh của BlackHole 16ch là chuẩn Atmos 9.1.6. Mã lại dùng một thứ tự khác. Chỉ 4 kênh đầu đúng, 12 kênh còn lại sai chỗ:

| Kênh (đếm từ 1) | macOS gửi | hearGOD đang đặt ở |
|---|---|---|
| 5-6 | bên hông | phía sau (135°) |
| 7-8 | phía sau | bên hông (90°) |
| 9-10 | trước, mở rộng (khoảng 60°, ngang tai) | trên cao phía trước |
| 11-12 | trên cao phía trước | trên cao phía sau |
| 13-14 | trên cao ở giữa | bên hông, ngang tai |
| 15-16 | trên cao phía sau | trên cao ở giữa |

Ngoài ra bảng bên trái, cột đo bên phải và phần tính dùng ba bộ tên khác nhau (`HRIRPanel.cpp`, `MultiChannelMeter.cpp`, `types.h`).

Cách sửa: đọc `kAudioDevicePropertyPreferredChannelLayout` của thiết bị vào, đổi nhãn kênh sang góc loa. Không đọc được thì dùng thứ tự `kAudioChannelLayoutTag_Atmos_9_1_6`. Một bảng duy nhất cho mọi nơi, kể cả head tracking và bản dòng lệnh. LFE cũng tìm theo nhãn.

Xong khi: test cho từng kênh một, tín hiệu ra khớp HRIR của đúng góc; ba nơi hiện cùng tên; nghe thử một file kiểm tra kênh Atmos.

### 2. An toàn cho tai (đã xong — #5, PR #18)

- **Vòng lặp âm (đọc mã).** Bản sửa dở mở BlackHole 16ch làm cả đầu vào lẫn đầu ra. Bình thường app chuyển sang tai nghe ngay sau đó. Nếu lúc mở app chưa cắm tai nghe đã lưu, tiếng ra quay lại đầu vào. Phải chặn hẳn việc vào và ra cùng một thiết bị.
- **Không có chặn đỉnh (đọc mã).** 16 kênh cộng lại rồi qua EQ, không có gì giữ dưới 0 dBFS. Thêm limiter ở cuối và chặn số hỏng (NaN). Chú ý `-ffast-math`, xem `AGENTS.md`.
- **Đổi EQ hoặc SOFA khi đang phát (đọc mã).** `setEngine` và `setEQ` thay con trỏ trong lúc luồng âm thanh có thể đang dùng. Có thể nổ tiếng hoặc văng app. Hướng sửa: luồng âm thanh tự nhận bản mới, bản cũ do luồng giao diện xóa.
- **Đổi thiết bị khác tần số mẫu (đọc mã).** Bộ lọc không được tính lại, nên EQ và HRIR lệch.
- **Cỡ khối (đọc mã).** Phần tính luôn xử lý 256 mẫu, không nhìn số mẫu thật của thiết bị. Thiết bị trả 512 thì nửa khối sau là rác; trả ít hơn 256 thì đọc quá vùng nhớ.

Xong khi: có test cho từng ý, và đổi EQ liên tục 200 lần khi đang phát mà không nổ tiếng.

### 3. CPU: từ khoảng 40 % xuống dưới 10 % (đã xong — #6, PR #16)

**Đo.** Gần như toàn bộ là vẽ giao diện, không phải âm thanh. **Đoán** chỗ tốn nhất, phải chạy `sample` để xác nhận trước khi sửa:
- Có ba đồng hồ: 50 lần/giây ở cửa sổ chính, 50 ở cột đo, 30 ở đồ thị.
- Đồ thị tính lại `pow`, `log` cho từng điểm ảnh và từng đường cong ở mỗi lần vẽ, dù chỉ phổ âm thay đổi.

Cách sửa:
1. Cửa sổ ẩn hoặc bị che: dừng vẽ hẳn.
2. Một nhịp chung 30 lần/giây.
3. Vẽ sẵn lưới và các đường cong đứng yên thành ảnh, chỉ vẽ lại khi đổi EQ hoặc đổi cỡ.
4. Bảng tra sẵn từ điểm ảnh sang tần số.

Xong khi: dưới 10 % lúc mở, dưới 3 % lúc ẩn, cùng bài nhạc và cùng cỡ cửa sổ.
Đừng tối ưu phần tính âm thanh: nó đã rất nhẹ.

### 4. Hụt tiếng mà app không báo (Bước 1 xong — #7, PR #19)

**Đọc mã.** `Xruns: 0` trong app luôn là 0, vì không chỗ nào tăng số đó. BlackHole và tai nghe chạy hai đồng hồ riêng. JUCE nối chúng bằng một bộ đệm và không bù lệch: khi lệch đủ xa, nó chèn khoảng lặng rồi bắt đầu lại.

Bước 1: hiện số thật từ `AudioIODevice::getXRunCount()`, nghe 2 giờ và ghi lại.
Bước 2, chỉ khi có hụt thật: dùng thiết bị gộp (Aggregate Device) có bù lệch, do app tự tạo.

### 5. Dùng hằng ngày không phải nghĩ (đã xong — #8, PR #20)

- **Thanh menu:** đổi EQ, đổi chế độ, chỉnh âm lượng mà không mở cửa sổ lớn. Đóng cửa sổ thì app vẫn chạy.
- **Tự đổi theo tai nghe:** nhớ EQ cho từng thiết bị ra. Các tai nghe cùng cắm một lỗ 3,5 mm thì macOS không phân biệt được: khi cắm, menu hỏi "tai nào?" bằng một cú bấm.
- **Mở thì chuyển, tắt thì trả:** mở app thì chuyển đầu ra hệ thống sang BlackHole, tắt app thì trả lại tai nghe. Hiện nay tắt app là máy im tiếng, vì đầu ra vẫn ở BlackHole (đọc mã).
- **Cài thật:** bản trong `/Applications` là 0.3.0, bản đang dùng nằm trong thư mục build. Thêm một lệnh cài và tùy chọn mở cùng máy.

### 6. Tự tính EQ ngay trong app (đã xong — #9, PR #21)

App đã có đường đo của tai nghe (Raw FR) và đường đích (Target). Thêm một nút "Tính EQ": tìm 10 bộ lọc để đường đo khớp đường đích, tự đặt preamp, lưu ra `.txt` cùng định dạng. Không cần qua web rồi tải file về.
Kèm **so sánh A/B cùng độ to**: bấm một phím để đổi giữa hai EQ hoặc tắt EQ. Không cân độ to thì tai luôn chọn bản to hơn.

### 7. Thiết kế lại giao diện (đã xong Hướng B — Focus Deck — #10)

Làm sau mục 1, 3 và 5, vì ba mục đó đổi nội dung màn hình. Những điều thấy trên ảnh chụp:
- Nút dùng mỗi ngày (đổi EQ, chế độ) to bằng nút dùng một lần (Raw FR, Target, Browse).
- Đồ thị không cân: các đường lệch xa nhau, phần trên bị cắt, phổ âm vẽ bằng thang khác nhưng không ghi. Đường Raw FR phải chỉnh tay bằng "Offset". Nên tự khớp theo trung bình 300 Hz - 3 kHz.
- Phổ ở dưới 200 Hz có bậc thang vì FFT chỉ có 2048 điểm.
- Bảng 16 dòng góc loa chiếm cả cột trái mà không bấm được. Thay bằng hình đầu người nhìn từ trên, loa sáng theo tiếng. Hình này cũng cho thấy ngay nếu kênh sai.
- Chữ 9,5-10 px, quá nhỏ. Ô logo trống. Còn ghi v0.1.0.

Vẽ hai hướng bằng HTML cho người dùng chọn trước khi viết C++.

### 8. Head tracking (theo dõi đầu): để dành tương lai (#11)

**Đọc mã.** `tools/face_tracker.py` không đo được góc quay đầu. Nó chỉ lấy khung mặt rồi đặt mắt, mũi, miệng theo tỉ lệ cố định, nên con số chủ yếu theo vị trí mặt trong hình. Khi bật còn ba lỗi:
- `FDL::loadHRIRPending` ghi vào `realBuf_`, trong lúc luồng âm thanh cũng dùng nó. Có thể gây tiếng lách tách.
- App không truyền bộ bù DFE cho head tracking, nên bật lên là đổi màu âm.
- Chỉ xoay 12 kênh, 4 kênh trên cao đứng yên.

Nếu còn muốn: dùng Vision có sẵn trong macOS (`VNDetectFaceRectanglesRequest` cho yaw, pitch, roll), bỏ Python.

### 9. Lỗi nhỏ, gom một PR (đã xong — #12, PR #15)

- Bộ lọc shelf hiểu Q theo nghĩa khác với AutoEQ. Lệch lớn nhất 1,08 dB ở 20 Hz (HE400SE 10 Filters) và 0,74 dB ở 12,7 kHz (ic100, kastor pro). Dùng `alpha = sin(w0) / (2Q)` (**đo**).
- Xóa EQ profile thì đồ thị mất nhưng tiếng vẫn còn EQ cũ (đọc mã).
- Cả 5 file của bộ LISTEN đều không mở được (**đo**, libmysofa lỗi 10001), dù README có ghi bộ này.
- FABIAN làm đứng app khoảng 14 giây vì đọc trên luồng giao diện. Đọc ở luồng nền.
- Số phiên bản ghi cứng `v0.1.0` ở ba chỗ. Dùng `JUCE_APPLICATION_VERSION_STRING`.
- CI không build app, chỉ build test.

### 10. CI/CD chạy local thay cho GitHub Actions (đã xong — #13)

- Tắt hai workflow trên GitHub (`CI`, `release.yml`) và xóa `.github/workflows/`.
- Dùng `scripts/ci.sh` (build `hearGOD_tests`, `hearGOD_app`, `hearGOD`, kiểm tra binary `.app` + `codesign` + `ctest`), `scripts/release.sh` (đóng gói `.dmg`), và `.githooks/pre-push`.

### 11. Kho AutoEq trong app, làm mượt `Calc EQ` & căn khớp `EQGraph` (đã xong — #26)

- Tích hợp `AutoEqCatalog` + `AutoEqPicker` (Hãng -> Tai nghe, tìm kiếm, thanh chữ cái `# A–Z`) cho `Raw FR...` và menu `Target...`.
- Làm mượt bước đầu `optimizePEQ` trên 6–8 kHz và tự căn đường `Raw + EQ` khớp `Target` trên `EQGraph`.

### 12. Sửa lõi `DFE` / `optimizePEQ` & nút bật/tắt `DFE` theo SOFA (đã xong — #28)

- **Vấn đề:** `DFECompensator` chạy lặp lên bộ đã chuẩn hoá DF (`SADIE II D1`) và đẩy treble `12–16 kHz` (+4 đến +12 dB), còn `optimizePEQ` đặt HighShelf xuống `5.4 kHz` để lách giới hạn dải cao. Ngoài ra trên GUI chưa có nút `DFE` (On/Off) để nghe đối chiếu từng bộ SOFA theo chuẩn Møller/Bernschütz.
- **Đã xong:**
  1. Sửa toán học `DFECompensator`: dùng phổ RMS, cửa sổ âm trực tiếp (~25 ms) cho BRIR, làm mượt `1/4` quãng tám và regularization dải cao (`> 7.5 kHz` tối đa `+2 dB`), bỏ ngưỡng đoán ngầm.
  2. Thêm nút `DFE` (On/Off) trên `HRIRPanel` lưu theo từng SOFA (mặc định OFF cho `SADIE II D1` / `dtf_*`, ON cho HRIR thô như `FABIAN`).
  3. Sửa `optimizePEQ`: phạt đáp tuyến cộng gộp vượt ngưỡng trên `7.8 kHz` (chặn HighShelf lách trần), hạn chế filter Q cao vụn ở bass, hỗ trợ `measurementRig` (`711` vs `5128`).
  4. Sửa lỗi hiển thị UTF-8 (`·`, `°`, `—`) và ẩn slot `INVALID` trên radar loa `HRIRPanel`.
  5. Sửa `readDeviceChannelLayout`: BlackHole 16ch báo nhãn `1..16` trên `ScopeInput` khiến 7 kênh surround/height bị thành `?` (`INVALID`) và bỏ phát; tự bỏ qua nhãn `1..N` giả và đọc đúng layout Atmos 9.1.6 từ `ScopeOutput`.

### 13. Gain cho chế độ Stereo EQ (đã xong — theo #8)

- **Vấn đề (đọc mã):** thanh Master Gain chỉ tác động lên lõi binaural. Ở chế độ Stereo EQ nó không làm gì, nên đổi chế độ là nhạc to vọt lên.
- **Đã xong:** `HearGodAudioProcessor` nhân cùng mức Gain trong nhánh stereo, trước EQ và limiter. Có test: đúng -20 dB, 0 dB giữ nguyên tín hiệu, +6 dB không vượt 0 dBFS.

## Đang mở

1. Nghe kiểm chứng `Xruns` (#7 Bước 2) và đo `check.sh cpu` / `check.sh shot` trên bản app mới khi bạn rảnh (hoặc tự chạy `scripts/install_app.sh` nếu muốn cập nhật `/Applications/hearGOD.app`).
2. Hai file sửa dở ở nhánh gốc (`MainComponent.cpp`, `MainComponent_device.cpp`) và `package.json`/`package-lock.json` (`headroom-ai`).
