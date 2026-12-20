# Simple Buffer Character Device Driver

## 1. Giới thiệu

Dự án xây dựng Linux Character Device Driver có tên `simplebuf`, cung cấp hai thiết bị `/dev/sbpipe0` và `/dev/sbpipe1`.

Driver sử dụng Ring Buffer để lưu trữ dữ liệu và hỗ trợ các thao tác:

- Open / Release
- Read / Write
- Blocking và Non-blocking I/O
- Poll
- Đồng bộ hóa bằng Mutex và Wait Queue

## 2. Cấu trúc thư mục

```text
endterm/
├── driver/          # Mã nguồn Linux device driver
├── test/            # Chương trình và script kiểm thử
├── README.md
└── .gitignore
```

## 3. Yêu cầu môi trường

- Linux hoặc Ubuntu chạy trong WSL/VM.
- GCC và Make.
- Linux kernel headers tương ứng với kernel đang chạy.
- Quyền sudo để nạp và gỡ kernel module.

## 4. Biên dịch driver

Di chuyển đến thư mục driver:

```bash
cd driver
make
```

Sau khi biên dịch thành công, file module `simplebuf.ko` được tạo ra.

Lưu ý: Module phải được biên dịch với kernel headers tương ứng với kernel đích.

## 5. Nạp driver

Nạp module:

```bash
sudo insmod simplebuf.ko
```

Kiểm tra module:

```bash
lsmod | grep simplebuf
```

Kiểm tra thiết bị:

```bash
ls -l /dev/sbpipe*
```

Kiểm tra thông báo kernel:

```bash
dmesg | tail -n 30
```

## 6. Biên dịch chương trình kiểm thử

Di chuyển đến thư mục test:

```bash
cd ../test
make
```

Sau khi biên dịch thành công, chương trình `test_all` được tạo ra.

## 7. Chạy kiểm thử

Đảm bảo driver đã được nạp trước khi chạy:

```bash
./run_tests.sh
```

Hoặc chạy trực tiếp:

```bash
sudo ./test_all
```

Script `run_tests.sh` tự động lưu kết quả chạy vào thư mục `test/logs/`.

## 8. Gỡ driver

Sau khi hoàn thành kiểm thử:

```bash
sudo rmmod simplebuf
```

Kiểm tra:

```bash
lsmod | grep simplebuf
```

## 9. Xem log

Log chương trình kiểm thử được lưu trong:

```text
test/logs/
```

Log kernel có thể được lưu bằng lệnh:

```bash
sudo dmesg -T > test/dmesg_log.txt
```

## 10. Lưu ý

- Không gỡ module khi vẫn còn tiến trình đang mở thiết bị.
- Cần nạp driver trước khi chạy chương trình kiểm thử.
- Nếu chạy trên máy ảo, cần biên dịch driver theo kernel của máy ảo đó.
- Không sử dụng file `.ko` được biên dịch cho kernel khác.
