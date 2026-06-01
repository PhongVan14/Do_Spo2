#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include "MAX30105.h"
#include <LiquidCrystal_I2C.h>

MAX30105 particleSensor;

LiquidCrystal_I2C lcd(0x27, 16, 2); 

// =======================================================
// CẤU HÌNH BỘ NHỚ LỌC (Tiền xử lý & SpO2)
// =======================================================
#define WINDOW_SIZE 5
long ir_window[WINDOW_SIZE];
long red_window[WINDOW_SIZE];
int window_index = 0;

#define SAMPLE_COUNT 100
long ir_filtered_buffer[SAMPLE_COUNT];
long red_filtered_buffer[SAMPLE_COUNT];
int sample_index = 0;

// =======================================================
// BIẾN THUẬT TOÁN NHỊP TIM
// =======================================================
float w_ir = 0.0;
const float alpha = 0.95;

bool is_above_zero = false; 
long last_beat_time = 0;
float BPM_hien_tai = 0;

const byte RATE_SIZE = 4;
byte rates[RATE_SIZE];
byte rateSpot = 0;

// =======================================================
// BIẾN QUẢN LÝ TRẠNG THÁI & GIAO DIỆN
// =======================================================
int dem_so_mau = 0;
const int SO_MAU_TOI_DA = 15;
bool session_completed = false; 
bool finger_lifted = false;     

int lcd_state = -1; 

// =======================================================
// HÀM TOÁN HỌC XỬ LÝ TÍN HIỆU
// =======================================================
long applyMovingAverage(long newVal, long array[]) {
  array[window_index] = newVal;
  long sum = 0;
  for (int i = 0; i < WINDOW_SIZE; i++) sum += array[i];
  return sum / WINDOW_SIZE;
}

float applyDCBlocker(float current_sample) {
  float prev_w = w_ir;
  w_ir = current_sample + (alpha * prev_w);
  return w_ir - prev_w;
}

void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print(" Khoi dong...   ");

  if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("LOI: Khong tim thay MAX30102!");
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Loi MAX30102!");
    while (1);
  }

  particleSensor.setup(60, 8, 2, 100, 411, 4096);
  
  for (byte i = 0; i < WINDOW_SIZE; i++) { ir_window[i] = 0; red_window[i] = 0; }
  for (byte i = 0; i < RATE_SIZE; i++) rates[i] = 0;
  
  Serial.println("HE THONG SAN SANG!");
  lcd.clear();
}

void loop() {
  particleSensor.check();

  while (particleSensor.available()) {
    long raw_IR = particleSensor.getFIFOIR();
    long raw_Red = particleSensor.getFIFORed();

    long filtered_IR = applyMovingAverage(raw_IR, ir_window);
    long filtered_Red = applyMovingAverage(raw_Red, red_window);
    
    window_index++;
    if (window_index >= WINDOW_SIZE) window_index = 0;

    if (!session_completed) {
      float ir_zero_centered = applyDCBlocker((float)filtered_IR);

      if (ir_zero_centered > 0.0 && is_above_zero == false) {
        is_above_zero = true; 
        long current_time = millis();
        long delta = current_time - last_beat_time;
        last_beat_time = current_time;

        if (delta > 300 && delta < 2000) { 
          float bpm_temp = 60000.0 / (float)delta;
          rates[rateSpot++] = (byte)bpm_temp;
          rateSpot %= RATE_SIZE;
          
          int beatAvg = 0, valid_count = 0;
          for (byte x = 0; x < RATE_SIZE; x++) {
            if (rates[x] > 0) { beatAvg += rates[x]; valid_count++; }
          }
          
          // CHIÊU THỨC MỚI: Bỏ qua nhịp đầu tiên để chống hiện số quá thấp!
          // Chỉ cập nhật BPM khi đã thu được ít nhất 2 nhịp (valid_count > 1)
          if (valid_count > 1) {
            BPM_hien_tai = beatAvg / valid_count;
          } else {
            BPM_hien_tai = 0; // Tiếp tục ép bằng 0 để giữ màn hình ở chữ "Dang do..."
          }
        }
      } 
      else if (ir_zero_centered < -10.0) { 
        is_above_zero = false;
      }
    }

    ir_filtered_buffer[sample_index] = filtered_IR;
    red_filtered_buffer[sample_index] = filtered_Red;
    sample_index++;

    if (sample_index >= SAMPLE_COUNT) {
      
      float dc_ir = 0, dc_red = 0;
      for (int i = 0; i < SAMPLE_COUNT; i++) {
        dc_ir += ir_filtered_buffer[i];
        dc_red += red_filtered_buffer[i];
      }
      dc_ir = dc_ir / SAMPLE_COUNT;
      dc_red = dc_red / SAMPLE_COUNT;

      float sum_sq_ir = 0, sum_sq_red = 0;
      for (int i = 0; i < SAMPLE_COUNT; i++) {
        sum_sq_ir += pow((ir_filtered_buffer[i] - dc_ir), 2);
        sum_sq_red += pow((red_filtered_buffer[i] - dc_red), 2);
      }
      float ac_ir = sqrt(sum_sq_ir / SAMPLE_COUNT);
      float ac_red = sqrt(sum_sq_red / SAMPLE_COUNT);

      // =======================================================
      // LOGIC MÀN HÌNH VÀ SERIAL ĐÃ ĐƯỢC CẬP NHẬT
      // =======================================================
      if (ac_ir < 50) {
        if (session_completed) {
          finger_lifted = true; 
          if (lcd_state != 0) {
            lcd.clear();
            lcd.setCursor(0, 0); lcd.print("San sang luot do");
            lcd.setCursor(0, 1); lcd.print("  Hay dat tay   ");
            Serial.println("--- Da nhac tay! San sang luot do tiep theo... ---");
            lcd_state = 0;
          }
        } else {
          if (lcd_state != 1) {
            lcd.clear();
            lcd.setCursor(0, 0); lcd.print(" May Do Nhip Tim");
            lcd.setCursor(0, 1); lcd.print("  Hay dat tay   "); // Thay đổi theo yêu cầu
            Serial.println("--- Hay dat tay vao cam bien ---");
            lcd_state = 1;
          }
        }
        BPM_hien_tai = 0; 
        w_ir = 0; 
      } 
      else {
        if (session_completed) {
          if (finger_lifted) {
            dem_so_mau = 0;
            session_completed = false;
            finger_lifted = false;
            BPM_hien_tai = 0;
            w_ir = 0;
            for (byte i = 0; i < RATE_SIZE; i++) rates[i] = 0; 
            Serial.println("\n>>> PHAT HIEN LUOT DO MOI! <<<");
          } else {
            if (lcd_state != 2) {
              lcd.clear();
              lcd.setCursor(0, 0); lcd.print(" DA HOAN THANH! ");
              lcd.setCursor(0, 1); lcd.print(" Vui long rut tay");
              Serial.println("Da hoan thanh 15 mau. Vui long nhac tay ra de reset thiet bi.");
              lcd_state = 2;
            }
          }
        }

        if (!session_completed) {
          float ratio_red = ac_red / dc_red;
          float ratio_ir = ac_ir / dc_ir;
          float R = ratio_red / ratio_ir;

          float SpO2 = (-45.060 * R * R) + (30.354 * R) + 94.845;
          if (SpO2 > 100.0) SpO2 = 100.0;
          if (SpO2 < 0.0) SpO2 = 0.0;

          if (BPM_hien_tai == 0) {
            if (lcd_state != 3) {
              lcd.clear();
              lcd.setCursor(0, 0); lcd.print("   Dang do...   "); // Thay đổi theo yêu cầu
              lcd.setCursor(0, 1); lcd.print(" Vui long doi.. ");
              Serial.println("Dang do... (Dang bo qua cac nhip dau tien de chong sai so)");
              lcd_state = 3;
            }
          } 
          else {
            dem_so_mau++; 
            lcd_state = 4;
            
            lcd.setCursor(0, 0);
            lcd.print("BPM:"); lcd.print((int)BPM_hien_tai);
            lcd.print("  SpO2:"); lcd.print((int)SpO2); lcd.print("%  "); 

            lcd.setCursor(0, 1);
            lcd.print("Mau:"); lcd.print(dem_so_mau);
            lcd.print("/15 R:"); lcd.print(R, 2); lcd.print("   ");

            Serial.print("[Mau "); Serial.print(dem_so_mau); Serial.print("/15] ");
            Serial.print("BPM: "); Serial.print(BPM_hien_tai);
            Serial.print(" | SpO2: "); Serial.print(SpO2);
            Serial.print(" % | He so R: "); Serial.println(R);

            if (dem_so_mau >= SO_MAU_TOI_DA) {
              session_completed = true; 
              finger_lifted = false;    
              Serial.println("=======================================================");
              Serial.println("DA THU THAP DU 15 MAU HOP LE! DUNG LUOT DO.");
              Serial.println("=======================================================");
            }
          }
        }
      }
      sample_index = 0; 
    }
    particleSensor.nextSample(); 
  }
}