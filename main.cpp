#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <libusb-1.0/libusb.h>
#include <thread>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb_image_resize2.h"

// Keyboard VID/PID
#define VENDOR_ID 0x258a
#define PRODUCT_ID 0x0187

// Constants
#define CTRL_TIMEOUT 1000
#define REPORT_ID 0x0309
#define INTERFACE_ID 1
#define PAYLOAD_SIZE 520
#define ACK_ENDPOINT 0x82
#define ACK_TIMEOUT 500

// TFT Dimensions
#define TFT_WIDTH 128
#define TFT_HEIGHT 128
#define TOTAL_PIXELS (TFT_WIDTH * TFT_HEIGHT)
#define BYTES_PER_PIXEL 2
#define TOTAL_DATA_SIZE (TOTAL_PIXELS * BYTES_PER_PIXEL)

volatile sig_atomic_t stop = 0;
void handle_signal(int) { stop = 1; }

class TFTDriver {
public:
  TFTDriver() {
    if (libusb_init(&ctx) < 0) {
      throw std::runtime_error("Failed to initialize libusb");
    }
  }

  ~TFTDriver() {
    close();
    libusb_exit(ctx);
  }

  bool open() {
    handle = libusb_open_device_with_vid_pid(ctx, VENDOR_ID, PRODUCT_ID);
    if (!handle)
      return false;

    if (libusb_kernel_driver_active(handle, INTERFACE_ID) == 1) {
      libusb_detach_kernel_driver(handle, INTERFACE_ID);
    }

    if (libusb_claim_interface(handle, INTERFACE_ID) < 0) {
      close();
      return false;
    }

    return true;
  }

  void close() {
    if (handle) {
      libusb_release_interface(handle, INTERFACE_ID);
      libusb_close(handle);
      handle = nullptr;
    }
  }

  uint16_t to_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
  }

  bool send_chunk(int frame_idx, int chunk_idx, const uint8_t *data,
                  size_t size) {
    std::vector<uint8_t> buffer(PAYLOAD_SIZE, 0);
    buffer[0] = 0x09;
    buffer[1] = 0x0c;
    buffer[3] = (uint8_t)frame_idx;
    buffer[4] = (uint8_t)chunk_idx;
    buffer[7] = 0x02;

    size_t to_copy = std::min((size_t)512, size);
    for (size_t i = 0; i < to_copy; ++i) {
      buffer[8 + i] = data[i];
    }

    int transferred =
        libusb_control_transfer(handle, 0x21, 0x09, REPORT_ID, INTERFACE_ID,
                                buffer.data(), PAYLOAD_SIZE, CTRL_TIMEOUT);

    if (transferred < 0)
      return false;

    // Flow control: Wait for ACK
    uint8_t ack_buf[8];
    int ack_len = 0;
    libusb_interrupt_transfer(handle, ACK_ENDPOINT, ack_buf, sizeof(ack_buf),
                              &ack_len, ACK_TIMEOUT);

    return (ack_len > 0);
  }

  bool start_upload(int frame_count) {
    // buffer[8] = chunks per frame (64), buffer[9] = total frames
    return send_transaction(0x0d, 0x01, 0x05, 64, (uint8_t)frame_count, 0x14);
  }

  bool end_upload(int frame_count) {
    // buffer[8] = 0, buffer[9] = total frames
    return send_transaction(0x0d, 0x01, 0x05, 0, (uint8_t)frame_count, 0x2d);
  }

  bool send_transaction(uint8_t cmd, uint8_t idx, uint8_t b6, uint8_t b8,
                        uint8_t b9, uint8_t b11) {
    std::vector<uint8_t> buffer(PAYLOAD_SIZE, 0);
    buffer[0] = 0x09;
    buffer[1] = cmd;
    buffer[4] = idx;
    buffer[6] = b6;
    buffer[8] = b8;
    buffer[9] = b9;
    buffer[11] = b11;

    int transferred =
        libusb_control_transfer(handle, 0x21, 0x09, REPORT_ID, INTERFACE_ID,
                                buffer.data(), PAYLOAD_SIZE, CTRL_TIMEOUT);

    if (transferred < 0)
      return false;

    // Wait for ACK
    uint8_t ack_buf[8];
    int ack_len = 0;
    libusb_interrupt_transfer(handle, ACK_ENDPOINT, ack_buf, sizeof(ack_buf),
                              &ack_len, ACK_TIMEOUT);

    return (ack_len > 0);
  }

  bool upload_animation(const std::vector<std::vector<uint8_t>> &frames) {
    if (frames.empty())
      return false;

    if (!start_upload((int)frames.size()))
      return false;

    for (size_t f = 0; f < frames.size(); ++f) {
      const auto &frame_data = frames[f];
      int chunk_idx = 0;
      for (size_t offset = 0; offset < frame_data.size(); offset += 512) {
        size_t remaining = frame_data.size() - offset;
        if (!send_chunk((int)f, chunk_idx++, &frame_data[offset], remaining))
          return false;
      }
    }

    if (!end_upload((int)frames.size()))
      return false;

    return true;
  }

  std::vector<std::vector<uint8_t>> load_resource(const std::string &path,
                                                  std::vector<int> &delays) {
    std::vector<std::vector<uint8_t>> frames;

    // Read file into memory
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
      return frames;
    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<char> buffer(size);
    if (!file.read(buffer.data(), size))
      return frames;

    int width, height, n_frames, comp;
    int *stb_delays = nullptr;
    uint8_t *data = stbi_load_gif_from_memory((uint8_t *)buffer.data(),
                                              (int)size, &stb_delays, &width,
                                              &height, &n_frames, &comp, 3);

    if (data) {
      for (int f = 0; f < n_frames; ++f) {
        uint8_t *frame_ptr = data + (f * width * height * 3);
        frames.push_back(process_frame(frame_ptr, width, height));
        delays.push_back(stb_delays[f]);
      }
      stbi_image_free(data);
      if (stb_delays)
        free(stb_delays);
    } else {
      // Try as static image
      int w, h, c;
      uint8_t *img = stbi_load_from_memory((uint8_t *)buffer.data(), (int)size,
                                           &w, &h, &c, 3);
      if (img) {
        frames.push_back(process_frame(img, w, h));
        delays.push_back(0);
        stbi_image_free(img);
      }
    }

    return frames;
  }

private:
  std::vector<uint8_t> process_frame(uint8_t *data, int w, int h) {
    std::vector<uint8_t> rgb565;
    rgb565.reserve(TOTAL_DATA_SIZE);

    // Calculate crop to maintain 1:1 aspect ratio (cover scaling)
    int crop_w, crop_h, crop_x, crop_y;
    if (w > h) {
      crop_w = h;
      crop_h = h;
      crop_x = (w - h) / 2;
      crop_y = 0;
    } else {
      crop_w = w;
      crop_h = w;
      crop_x = 0;
      crop_y = (h - w) / 2;
    }

    // Resize crop area to 128x128
    std::vector<uint8_t> resized_data(TFT_WIDTH * TFT_HEIGHT * 3);
    const uint8_t *src_ptr = data + (crop_y * w + crop_x) * 3;

    stbir_resize_uint8_srgb(src_ptr, crop_w, crop_h, w * 3, resized_data.data(),
                            TFT_WIDTH, TFT_HEIGHT, 0, (stbir_pixel_layout)3);

    for (int i = 0; i < TOTAL_PIXELS; ++i) {
      uint8_t r = resized_data[i * 3 + 0];
      uint8_t g = resized_data[i * 3 + 1];
      uint8_t b = resized_data[i * 3 + 2];

      uint16_t p = to_rgb565(r, g, b);
      rgb565.push_back((p >> 8) & 0xFF);
      rgb565.push_back(p & 0xFF);
    }
    return rgb565;
  }

  libusb_context *ctx = nullptr;
  libusb_device_handle *handle = nullptr;
};

int main(int argc, char **argv) {
  if (argc < 2) {
    std::cout << "Usage: " << argv[0] << " <image_or_gif_path>" << std::endl;
    return 1;
  }

  signal(SIGINT, handle_signal);

  try {
    TFTDriver driver;
    if (!driver.open()) {
      std::cerr << "Could not open keyboard device. Are you root?" << std::endl;
      return 1;
    }

    std::vector<int> delays;
    auto frames = driver.load_resource(argv[1], delays);
    if (frames.empty()) {
      std::cerr << "Failed to load resource." << std::endl;
      return 1;
    }

    std::cout << "Uploading " << frames.size() << " frames..." << std::endl;
    if (!driver.upload_animation(frames)) {
      std::cerr << "Failed to upload animation." << std::endl;
      return 1;
    }
    std::cout << "Upload successful!" << std::endl;

  } catch (const std::exception &e) {
    std::cerr << "Error: " << e.what() << std::endl;
    return 1;
  }

  return 0;
}
