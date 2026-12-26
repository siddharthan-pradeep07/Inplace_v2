#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_TCS34725.h>

const int joystickXPin = D0;
const int joystickYPin = D1;
const int buttonPin = D2;
const int speakerPin = D6;
const int ledPin = D7;

const int screenWidth = 128;
const int screenHeight = 64;
const uint8_t oledAddress = 0x3C;

const int displayRefreshIntervalMs = 100;
const int serialPrintIntervalMs = 500;

Adafruit_SSD1306 display(screenWidth, screenHeight, &Wire, -1);
Adafruit_TCS34725 colorSensor = Adafruit_TCS34725(TCS34725_INTEGRATIONTIME_50MS, TCS34725_GAIN_4X);

bool oledFound = false;
bool colorSensorFound = false;

uint16_t rawRed = 0;
uint16_t rawGreen = 0;
uint16_t rawBlue = 0;
uint16_t rawClear = 0;

unsigned long lastDisplayUpdateTime = 0;
unsigned long lastSerialPrintTime = 0;

void scanI2cDevices() {
  Serial.println("I2C scan:");
  int deviceCount = 0;
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  found device at 0x%02X\n", address);
      deviceCount++;
    }
  }
  if (deviceCount == 0) {
    Serial.println("  no devices found");
  }
}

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
  scanI2cDevices();

  oledFound = display.begin(SSD1306_SWITCHCAPVCC, oledAddress);
  Serial.println(oledFound ? "OLED: OK" : "OLED: not found");

  colorSensorFound = colorSensor.begin();
  Serial.println(colorSensorFound ? "TCS34725: OK" : "TCS34725: not found");

  if (oledFound) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(2);
    display.setCursor(10, 10);
    display.println("HW TEST");
    display.setTextSize(1);
    display.setCursor(10, 40);
    display.println(colorSensorFound ? "Sensor OK" : "Sensor missing");
    display.display();
  }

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
  int joystickX = analogRead(joystickXPin);
  int joystickY = analogRead(joystickYPin);

  if (buttonPressed) {
    digitalWrite(ledPin, HIGH);
    tone(speakerPin, map(joystickX, 0, 4095, 300, 2000));
  } else {
    digitalWrite(ledPin, LOW);
    noTone(speakerPin);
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

  if (oledFound) {
    const int boxX = 88;
    const int boxY = 0;
    const int boxWidth = 40;
    const int boxHeight = 40;

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    display.setCursor(0, 0);
    display.printf("X:%4d", joystickX);
    display.setCursor(0, 9);
    display.printf("Y:%4d", joystickY);
    display.setCursor(0, 18);
    display.printf("BTN:%s", buttonPressed ? "DOWN" : "UP");
    display.setCursor(0, 27);
    display.printf("LED:%s", buttonPressed ? "ON" : "OFF");

    display.drawRect(boxX, boxY, boxWidth, boxHeight, SSD1306_WHITE);
    int dotX = map(joystickX, 0, 4095, boxX + 3, boxX + boxWidth - 4);
    int dotY = map(joystickY, 0, 4095, boxY + 3, boxY + boxHeight - 4);
    display.fillCircle(dotX, dotY, 3, SSD1306_WHITE);

    display.drawLine(0, 43, 127, 43, SSD1306_WHITE);
    display.setCursor(0, 46);
    if (colorSensorFound) {
      display.printf("R%3d G%3d B%3d", red, green, blue);
      display.setCursor(0, 55);
      display.printf("%s %uK %ulx", getDominantColorName(red, green, blue), colorTemperature, lux);
    } else {
      display.print("TCS34725 not found");
    }
    display.display();
  }

  if (millis() - lastSerialPrintTime >= serialPrintIntervalMs) {
    lastSerialPrintTime = millis();
    Serial.printf("X=%4d Y=%4d BTN=%s | R=%u G=%u B=%u C=%u | %uK %ulx\n",
                  joystickX, joystickY, buttonPressed ? "DOWN" : "UP",
                  rawRed, rawGreen, rawBlue, rawClear, colorTemperature, lux);
  }
}