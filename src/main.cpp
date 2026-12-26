#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <Adafruit_TCS34725.h>

const int joystickXPin = D0;
const int joystickYPin = D1;
const int buttonPin = D2;
const int speakerPin = D6;
const int ledPin = D8;

const int displayRefreshIntervalMs = 100;
const int serialPrintIntervalMs = 500;

U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
Adafruit_TCS34725 colorSensor = Adafruit_TCS34725(TCS34725_INTEGRATIONTIME_50MS, TCS34725_GAIN_4X);

bool colorSensorFound = false;
bool tonePlaying = false;

uint16_t rawRed = 0;
uint16_t rawGreen = 0;
uint16_t rawBlue = 0;
uint16_t rawClear = 0;

unsigned long lastDisplayUpdateTime = 0;
unsigned long lastSerialPrintTime = 0;

void playBeep(int frequency, int durationMs) {
  tone(speakerPin, frequency);
  delay(durationMs);
  noTone(speakerPin);
}

uint8_t normalizeColor(uint16_t channel, uint16_t clear) {
  if (clear == 0) {
    return 0;
  }
  uint32_t value = (uint32_t)channel * 255 / clear;
  return value > 255 ? 255 : value;
}

const char* getDominantColorName(uint8_t red, uint8_t green, uint8_t blue) {
  if (red < 30 && green < 30 && blue < 30) return "DARK";
  if (red > 200 && green > 200 && blue > 200) return "WHITE";
  if (red >= green && red >= blue) return "RED";
  if (green >= red && green >= blue) return "GREEN";
  return "BLUE";
}

void drawLine(int y, const char* text) {
  display.drawStr(0, y, text);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("Hardware test started");

  pinMode(buttonPin, INPUT_PULLUP);
  pinMode(ledPin, OUTPUT);
  pinMode(speakerPin, OUTPUT);
  digitalWrite(ledPin, LOW);
  digitalWrite(speakerPin, LOW);

  analogReadResolution(12);

  Wire.begin();
  display.begin();
  display.setFont(u8g2_font_6x10_tf);

  colorSensorFound = colorSensor.begin();
  Serial.println(colorSensorFound ? "TCS34725: OK" : "TCS34725: not found");

  display.clearBuffer();
  display.setFont(u8g2_font_ncenB14_tr);
  display.drawStr(10, 30, "HW TEST");
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(10, 50, colorSensorFound ? "Sensor OK" : "Sensor missing");
  display.sendBuffer();

  for (int blinkCount = 0; blinkCount < 3; blinkCount++) {
    digitalWrite(ledPin, HIGH);
    delay(150);
    digitalWrite(ledPin, LOW);
    delay(150);
  }

  playBeep(523, 120);
  playBeep(659, 120);
  playBeep(784, 160);

  delay(500);
}

void loop() {
  bool buttonPressed = (digitalRead(buttonPin) == LOW);
  int rawJoystickX = analogRead(joystickXPin);
  int rawJoystickY = analogRead(joystickYPin);
  int joystickX = 4095 - rawJoystickY;
  int joystickY = rawJoystickX;

  if (buttonPressed) {
    digitalWrite(ledPin, HIGH);
    tone(speakerPin, map(joystickX, 0, 4095, 300, 2000));
    tonePlaying = true;
  } else {
    digitalWrite(ledPin, LOW);
    if (tonePlaying) {
      noTone(speakerPin);
      tonePlaying = false;
    }
  }

  if (millis() - lastDisplayUpdateTime < displayRefreshIntervalMs) {
    return;
  }
  lastDisplayUpdateTime = millis();

  if (colorSensorFound) {
    colorSensor.getRawData(&rawRed, &rawGreen, &rawBlue, &rawClear);
  }

  uint8_t red = normalizeColor(rawRed, rawClear);
  uint8_t green = normalizeColor(rawGreen, rawClear);
  uint8_t blue = normalizeColor(rawBlue, rawClear);

  uint16_t colorTemperature = 0;
  uint16_t lux = 0;
  if (colorSensorFound) {
    colorTemperature = colorSensor.calculateColorTemperature_dn40(rawRed, rawGreen, rawBlue, rawClear);
    lux = colorSensor.calculateLux(rawRed, rawGreen, rawBlue);
  }

  const int boxX = 88;
  const int boxY = 0;
  const int boxWidth = 40;
  const int boxHeight = 40;
  char lineBuffer[32];

  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);

  snprintf(lineBuffer, sizeof(lineBuffer), "X:%4d", joystickX);
  drawLine(9, lineBuffer);
  snprintf(lineBuffer, sizeof(lineBuffer), "Y:%4d", joystickY);
  drawLine(19, lineBuffer);
  snprintf(lineBuffer, sizeof(lineBuffer), "BTN:%s", buttonPressed ? "DOWN" : "UP");
  drawLine(29, lineBuffer);
  snprintf(lineBuffer, sizeof(lineBuffer), "LED:%s", buttonPressed ? "ON" : "OFF");
  drawLine(39, lineBuffer);

  display.drawFrame(boxX, boxY, boxWidth, boxHeight);
  int dotX = map(joystickX, 0, 4095, boxX + 3, boxX + boxWidth - 4);
  int dotY = map(joystickY, 0, 4095, boxY + 3, boxY + boxHeight - 4);
  display.drawDisc(dotX, dotY, 3);

  display.drawHLine(0, 43, 128);
  if (colorSensorFound) {
    snprintf(lineBuffer, sizeof(lineBuffer), "R%3d G%3d B%3d", red, green, blue);
    drawLine(53, lineBuffer);
    snprintf(lineBuffer, sizeof(lineBuffer), "%s %uK %ulx", getDominantColorName(red, green, blue), colorTemperature, lux);
    drawLine(63, lineBuffer);
  } else {
    drawLine(53, "TCS34725 not found");
  }
  display.sendBuffer();

  if (millis() - lastSerialPrintTime >= serialPrintIntervalMs) {
    lastSerialPrintTime = millis();
    Serial.printf("X=%4d Y=%4d BTN=%s | R=%u G=%u B=%u C=%u | %uK %ulx\n",
                  joystickX, joystickY, buttonPressed ? "DOWN" : "UP",
                  rawRed, rawGreen, rawBlue, rawClear, colorTemperature, lux);
  }
}