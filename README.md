# Keyboard TFT Driver (C++ POC)

A high-performance C++ utility to interface with mechanical keyboard TFT displays via raw USB HID control transfers. This project bypasses the need for proprietary software by communicating directly with the keyboard's display controller.

Coded with the generous help of LLMs and Wireshark :)

---

## 🛠 Project Structure

- **Hardware Target:** Mechanical Keyboards with custom HID TFT interfaces.
- **Protocol:** USB HID Class-Specific Requests (`SET_REPORT`).
- **Library:** `libusb-1.0`

## 📊 Protocol Specification

Based on packet capture analysis, the communication follows this specific structure:

### 1. The Control Transfer
| Parameter | Value | Details |
| :--- | :--- | :--- |
| **Endpoint** | `0x00` | Default Control Endpoint |
| **bmRequestType** | `0x21` | Host-to-Device | Class | Interface |
| **bRequest** | `0x09` | SET_REPORT |
| **wValue** | `0x0309` | Report Type (Feature) & Report ID |
| **wIndex** | `0x0001` | Interface 1 (Display Interface) |
| **Length** | `520` | Total packet size in bytes |

### 2. Payload Header (8 Bytes)
Each 520-byte payload starts with an 8-byte header before the 512-byte pixel data:
`09 0C 00 00 [IDX] 00 00 02`
- **Bytes 0-1:** `09 0C` - Chunk Command.
- **Byte 4:** `Sequence Index` - Increments per chunk (0x00, 0x01, 0x02...).
- **Byte 7:** `02` - Always 0x02 for data chunks.

### 3. Commit Command (12 Bytes + Padding)
After sending all 64 chunks, a commit command must be sent to refresh the display:
`09 0D 00 00 01 00 05 00 00 01 00 2D`
- **Bytes 0-1:** `09 0D` - Commit Command.
- **Byte 4:** `01`.
- **Byte 6:** `05`.
- **Byte 11:** `2D`.

---

## 🚀 Getting Started

### Prerequisites
- **Linux:** `sudo apt install libusb-1.0-0-dev g++`
- **Windows:** Install [vcpkg](https://vcpkg.io/) then `vcpkg install libusb`.
- **Zadig (Windows Only):** You must use Zadig to switch the driver of **Interface 1** of your keyboard to **WinUSB**.

### Compiling
```bash
g++ main.cpp -o tft_tool -lusb-1.0
```

### Running (Linux)
```bash
# Static Image
sudo ./tft_tool my_image.png

# Animated GIF (will loop automatically)
sudo ./tft_tool animation.gif
```

---

## 🧠 Evolutionary Roadmap

### ✅ Phase 1: The Image Processor (Completed)
The TFT expects **RGB565** (16-bit color). We've implemented `stb_image` and `stb_image_resize2` to handle any image format and scale it perfectly to 128x128. Communication uses 512-byte chunks with a 256-byte overlap (step).

### ✅ Phase 2: Flow Control (Handshaking) (Completed)
The driver now listens on Endpoint `0x82` for an ACK after every control transfer, ensuring we don't overwhelm the device buffer.

### ✅ Phase 3: Animation Engine (Completed)
GIF decoding is supported. The tool calculates frame delays and loops animations indefinitely.

---

## ⚠️ Safety Warning
This tool interacts with hardware at a low level. Ensure you are targeting the correct **Interface ID** (usually 1). Targeting Interface 0 may temporarily disable your keyboard's ability to type until it is replugged.
