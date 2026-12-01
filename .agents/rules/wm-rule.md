---
trigger: always_on
---

# Quy tắc Kiến trúc & Bản quyền `elmirawm` (Clean-Room MIT)

1. **Giấy phép & Nguồn sạch (Clean-Room MIT)**:
   - Toàn bộ mã nguồn mới của `elmirawm` phát hành theo giấy phép duy nhất **MIT** (`SPDX-License-Identifier: MIT`).
   - **Tuyệt đối không** sao chép mã nguồn, hàm hay cấu trúc từ `dwl` (`GPL-3.0-or-later`), `labwc` (`GPL-2.0-only`), hoặc bất kỳ compositor GPL nào. Chỉ sử dụng API công khai của `libwlroots-0.20` (`MIT`) và khung tham khảo từ `tinywl` (`CC0 1.0`).

2. **Giao thức chuẩn Wayland**:
   - Triển khai `wlr-layer-shell-v1`, `wlr-foreign-toplevel-management-v1`, `wlr-output-management-v1`, `wlr-output-power-management-v1`, `xdg-decoration-v1`, `text-input-v3`, `input-method-v2`, `virtual-keyboard-v1`.
   - Hỗ trợ cắm/rút màn hình (hot-plug / hot-unplug): tự động dời cửa sổ về vùng khả dụng của màn hình còn hoạt động.

3. **Bố cục & Giao diện MD3**:
   - **Floating-first**: mọi cửa sổ mới mặc định nổi, căn giữa hoặc cascade theo `usable_area` (không bao giờ gán `(0, 0)` mặc định). Tiling chỉ là chế độ fallback bật thủ công.
   - **Snapping**: kéo sát cạnh/góc hiển thị preview chia đôi, chia tư, hoặc maximize.
   - **HiDPI MD3 SSD & Menu**: tách logic render Cairo/Pango tại `render_titlebar.c` và `render_menu.c`, hỗ trợ `scale`, luôn giải phóng tài nguyên (`cairo_destroy`, `cairo_surface_destroy`, `g_object_unref`, `wlr_buffer_drop`).

4. **Cấu trúc mô-đun & Vận hành**:
   - Tách rõ `src/main.c`, `src/output.c`, `src/view.c`, `src/input.c`, `src/xwayland.c`, `src/util.c`, `src/log.c`, `config_loader.c`.
   - Nạp cấu hình TOML qua `tomlc99` (`MIT`); hỗ trợ hot-reload (`SIGHUP`) an toàn khi file lỗi cú pháp.
   - Log phân cấp (`DEBUG`, `INFO`, `WARN`, `ERROR`) ra `stderr`.
