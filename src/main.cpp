#include <Arduino.h>
#include <Wire.h>
#include <stdarg.h>
#include <math.h>
#include <U8g2lib.h>
#include <Adafruit_TCS34725.h>
#include <LittleFS.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>

const int joystickXPin = D0;
const int joystickYPin = D1;
const int buttonPin = D2;
const int speakerPin = D6;
const int torchPin = D7;
const int ledPin = D8;

const int screenWidth = 128;
const int screenHeight = 64;
const int headerHeight = 9;
const int frameIntervalMs = 33;
const int joystickThreshold = 900;
const int joystickDeadZone = 250;
const int longPressMs = 800;
const int directionDelayMs = 350;
const int directionRepeatMs = 140;

U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
Adafruit_TCS34725 colorSensor = Adafruit_TCS34725(TCS34725_INTEGRATIONTIME_50MS, TCS34725_GAIN_4X);

enum colorIndex { colorDark, colorWhite, colorRed, colorGreen, colorBlue, colorYellow };
const char* colorLabels[] = {"DARK", "WHITE", "RED", "GREEN", "BLUE", "YELLOW"};

bool colorSensorFound = false;
uint16_t rawRed = 0;
uint16_t rawGreen = 0;
uint16_t rawBlue = 0;
uint16_t rawClear = 0;

int centerX = 1911;
int centerY = 2184;
int stickX = 0;
int stickY = 0;
int stickEventX = 0;
int stickEventY = 0;
bool directionHeld = false;
unsigned long directionNextTime = 0;
bool buttonDown = false;
bool buttonPressedEvent = false;
bool buttonLongEvent = false;
bool longPressHandled = false;
unsigned long buttonPressStart = 0;

bool soundEnabled = true;
int contrastLevel = 255;
bool continuousTone = false;
unsigned long ledOffTime = 0;
unsigned long lastFrameTime = 0;
int currentApp = -1;

void readStick(int &x, int &y) {
  int rawX = analogRead(joystickXPin);
  int rawY = analogRead(joystickYPin);
  x = 4095 - rawY;
  y = rawX;
}

void calibrateStick() {
  long sumX = 0;
  long sumY = 0;
  for (int sample = 0; sample < 32; sample++) {
    int x;
    int y;
    readStick(x, y);
    sumX += x;
    sumY += y;
    delay(5);
  }
  centerX = sumX / 32;
  centerY = sumY / 32;
}

bool stickUp() { return stickY < -joystickThreshold; }
bool stickDown() { return stickY > joystickThreshold; }
bool stickLeft() { return stickX < -joystickThreshold; }
bool stickRight() { return stickX > joystickThreshold; }

void updateInput() {
  int x;
  int y;
  readStick(x, y);
  stickX = x - centerX;
  stickY = y - centerY;

  stickEventX = 0;
  stickEventY = 0;
  bool active = stickUp() || stickDown() || stickLeft() || stickRight();
  if (active) {
    if (!directionHeld || millis() >= directionNextTime) {
      unsigned long waitMs = directionHeld ? directionRepeatMs : directionDelayMs;
      directionHeld = true;
      directionNextTime = millis() + waitMs;
      if (abs(stickX) > abs(stickY)) {
        stickEventX = stickX > 0 ? 1 : -1;
      } else {
        stickEventY = stickY > 0 ? 1 : -1;
      }
    }
  } else {
    directionHeld = false;
  }

  bool nowDown = (digitalRead(buttonPin) == LOW);
  buttonPressedEvent = nowDown && !buttonDown;
  buttonLongEvent = false;
  if (buttonPressedEvent) {
    buttonPressStart = millis();
    longPressHandled = false;
  }
  if (nowDown && !longPressHandled && millis() - buttonPressStart >= (unsigned long)longPressMs) {
    buttonLongEvent = true;
    longPressHandled = true;
  }
  buttonDown = nowDown;
}

void beep(int frequency, int durationMs) {
  if (!soundEnabled) {
    return;
  }
  tone(speakerPin, frequency);
  delay(durationMs);
  noTone(speakerPin);
}

void startTone(int frequency) {
  if (!soundEnabled) {
    return;
  }
  tone(speakerPin, frequency);
  continuousTone = true;
}

void stopTone() {
  if (continuousTone) {
    noTone(speakerPin);
    continuousTone = false;
  }
}

void playGameOverTone() {
  beep(400, 120);
  beep(300, 120);
  beep(200, 200);
}

void flashLed(int durationMs) {
  digitalWrite(ledPin, HIGH);
  ledOffTime = millis() + durationMs;
}

void setTorch(int level) {
  analogWrite(torchPin, constrain(level, 0, 255));
}

void drawText(int x, int y, const char* format, ...) {
  char buffer[40];
  va_list arguments;
  va_start(arguments, format);
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  display.drawStr(x, y, buffer);
}

void drawCentered(int y, const char* text) {
  int x = (screenWidth - display.getStrWidth(text)) / 2;
  display.drawStr(x, y, text);
}

void drawHeader(const char* title, const char* rightText) {
  display.setDrawColor(1);
  display.drawBox(0, 0, screenWidth, headerHeight);
  display.setDrawColor(0);
  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(3, 7, title);
  display.drawStr(screenWidth - display.getStrWidth(rightText) - 3, 7, rightText);
  display.setDrawColor(1);
}

void drawTriangleOutline(int x0, int y0, int x1, int y1, int x2, int y2) {
  display.drawLine(x0, y0, x1, y1);
  display.drawLine(x1, y1, x2, y2);
  display.drawLine(x2, y2, x0, y0);
}

void drawScore(const char* text) {
  display.setFont(u8g2_font_5x7_tr);
  int width = display.getStrWidth(text);
  int left = screenWidth - width - 3;
  display.setDrawColor(0);
  display.drawBox(left - 2, 0, width + 4, 9);
  display.setDrawColor(1);
  display.drawStr(left, 7, text);
}

void drawGameOver(const char* title, int score, int best) {
  char buffer[32];
  display.clearBuffer();
  display.drawRFrame(6, 6, 116, 52, 4);
  display.setFont(u8g2_font_5x7_tr);
  drawCentered(17, title);
  display.setFont(u8g2_font_ncenB10_tr);
  drawCentered(33, "GAME OVER");
  display.setFont(u8g2_font_6x10_tf);
  snprintf(buffer, sizeof(buffer), "SCORE %d  BEST %d", score, best);
  drawCentered(45, buffer);
  if ((millis() / 500) % 2 == 0) {
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(54, "PRESS TO RETRY");
  }
  display.sendBuffer();
}

void readSensor() {
  if (colorSensorFound) {
    colorSensor.getRawData(&rawRed, &rawGreen, &rawBlue, &rawClear);
  }
}

int normalizeColor(uint16_t channel) {
  uint16_t brightest = max(rawRed, max(rawGreen, rawBlue));
  if (brightest == 0) {
    return 0;
  }
  return (long)channel * 255 / brightest;
}

int detectColor() {
  if (rawClear < 60) {
    return colorDark;
  }
  int total = rawRed + rawGreen + rawBlue;
  if (total == 0) {
    return colorDark;
  }
  int redShare = rawRed * 100 / total;
  int greenShare = rawGreen * 100 / total;
  int blueShare = rawBlue * 100 / total;
  int highest = max(redShare, max(greenShare, blueShare));
  int lowest = min(redShare, min(greenShare, blueShare));
  if (highest - lowest < 14) {
    return colorWhite;
  }
  if (blueShare >= redShare && blueShare >= greenShare) {
    return colorBlue;
  }
  if (blueShare < 22 && abs(redShare - greenShare) < 12) {
    return colorYellow;
  }
  if (greenShare > redShare) {
    return colorGreen;
  }
  return colorRed;
}

uint16_t readLux() {
  if (!colorSensorFound) {
    return 0;
  }
  return colorSensor.calculateLux(rawRed, rawGreen, rawBlue);
}

struct PixelGlyph {
  char letter;
  uint8_t width;
  const char* rows[7];
};

const PixelGlyph pixelGlyphs[] = {
  {'I', 3, {"###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"}},
  {'N', 5, {"#...#", "##..#", "##..#", "#.#.#", "#..##", "#..##", "#...#"}},
  {'P', 5, {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
  {'L', 5, {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
  {'A', 5, {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
  {'C', 5, {".####", "#....", "#....", "#....", "#....", "#....", ".####"}},
  {'E', 5, {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
  {'V', 5, {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
  {'2', 5, {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}}
};
const int pixelGlyphCount = sizeof(pixelGlyphs) / sizeof(pixelGlyphs[0]);
const int pixelGlyphHeight = 7;

const PixelGlyph* findGlyph(char letter) {
  for (int index = 0; index < pixelGlyphCount; index++) {
    if (pixelGlyphs[index].letter == letter) {
      return &pixelGlyphs[index];
    }
  }
  return nullptr;
}

int pixelTextColumns(const char* text) {
  int columns = 0;
  for (int index = 0; text[index] != '\0'; index++) {
    const PixelGlyph* glyph = findGlyph(text[index]);
    if (glyph) {
      columns += glyph->width + (text[index + 1] != '\0' ? 1 : 0);
    }
  }
  return columns;
}

void drawPixelText(const char* text, int left, int top, int cell, int revealColumns) {
  int cursor = 0;
  for (int index = 0; text[index] != '\0'; index++) {
    const PixelGlyph* glyph = findGlyph(text[index]);
    if (!glyph) {
      continue;
    }
    for (int row = 0; row < pixelGlyphHeight; row++) {
      for (int column = 0; column < glyph->width; column++) {
        if (glyph->rows[row][column] != '#' || cursor + column >= revealColumns) {
          continue;
        }
        display.drawBox(left + (cursor + column) * cell, top + row * cell, cell, cell);
      }
    }
    cursor += glyph->width + 1;
  }
}

void showSplash() {
  const char* title = "INPLACE";
  const char* version = "V2";
  const int titleCell = 3;
  const int versionCell = 2;
  int titleWidth = pixelTextColumns(title) * titleCell;
  int versionWidth = pixelTextColumns(version) * versionCell;
  int titleLeft = (screenWidth - titleWidth) / 2;
  int versionLeft = titleLeft + titleWidth - versionWidth;
  const int titleTop = 10;
  const int versionTop = 40;
  int totalColumns = pixelTextColumns(title);

  for (int step = 0; step <= totalColumns + 12; step++) {
    display.clearBuffer();
    drawPixelText(title, titleLeft, titleTop, titleCell, step);
    drawPixelText(version, versionLeft, versionTop, versionCell, step - totalColumns + 4);
    display.sendBuffer();
    delay(25);
  }
  display.drawHLine(titleLeft, 34, titleWidth);
  display.sendBuffer();
  beep(784, 70);
  beep(1047, 140);
  delay(900);
}

bool scannerHold = false;

void scannerInit() {
  scannerHold = false;
}

void drawColorBar(int x, int y, const char* label, int value) {
  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(x, y + 8, label);
  display.drawFrame(x + 9, y, 46, 10);
  display.drawBox(x + 11, y + 2, value * 42 / 255, 6);
}

void scannerUpdate() {
  if (buttonPressedEvent) {
    scannerHold = !scannerHold;
    digitalWrite(ledPin, scannerHold ? HIGH : LOW);
    beep(scannerHold ? 1500 : 900, 40);
  }
  if (!scannerHold) {
    readSensor();
  }
  int detected = detectColor();
  uint16_t temperature = colorSensorFound ? colorSensor.calculateColorTemperature_dn40(rawRed, rawGreen, rawBlue, rawClear) : 0;

  display.clearBuffer();
  drawHeader("COLOR SCAN", scannerHold ? "HOLD" : "LIVE");
  display.setFont(u8g2_font_ncenB10_tr);
  display.drawStr(4, 28, colorLabels[detected]);
  display.setFont(u8g2_font_5x7_tr);
  drawText(4, 42, "%uK", temperature);
  drawText(4, 51, "%u lx", readLux());
  display.setFont(u8g2_font_4x6_tr);
  display.drawStr(4, 62, "PRESS: HOLD");
  display.drawVLine(62, 11, 52);
  drawColorBar(68, 13, "R", normalizeColor(rawRed));
  drawColorBar(68, 29, "G", normalizeColor(rawGreen));
  drawColorBar(68, 45, "B", normalizeColor(rawBlue));
  display.sendBuffer();
}

const int matchDurationMs = 30000;
const int matchHoldMs = 500;
int matchTarget = -1;
int matchScore = 0;
int matchBest = 0;
bool matchOver = false;
unsigned long matchEndTime = 0;
unsigned long matchHoldStart = 0;

void matchPickTarget() {
  int options[] = {colorRed, colorGreen, colorBlue, colorYellow};
  int next;
  do {
    next = options[random(4)];
  } while (next == matchTarget);
  matchTarget = next;
  matchHoldStart = 0;
}

void matchInit() {
  matchScore = 0;
  matchOver = false;
  matchTarget = -1;
  matchPickTarget();
  matchEndTime = millis() + matchDurationMs;
}

void matchUpdate() {
  if (matchOver) {
    drawGameOver("COLOR MATCH", matchScore, matchBest);
    if (buttonPressedEvent) {
      matchInit();
    }
    return;
  }

  if (buttonPressedEvent) {
    matchPickTarget();
    beep(600, 20);
  }

  readSensor();
  int detected = detectColor();
  if (detected == matchTarget) {
    if (matchHoldStart == 0) {
      matchHoldStart = millis();
    } else if (millis() - matchHoldStart >= (unsigned long)matchHoldMs) {
      matchScore++;
      beep(1500, 30);
      flashLed(150);
      matchPickTarget();
    }
  } else {
    matchHoldStart = 0;
  }

  if (millis() >= matchEndTime) {
    matchOver = true;
    if (matchScore > matchBest) {
      matchBest = matchScore;
    }
    playGameOverTone();
    return;
  }

  long timeLeft = matchEndTime - millis();
  int holdWidth = matchHoldStart == 0 ? 0 : (millis() - matchHoldStart) * 124 / matchHoldMs;
  holdWidth = constrain(holdWidth, 0, 124);
  char scoreText[16];
  snprintf(scoreText, sizeof(scoreText), "SCORE %d", matchScore);

  display.clearBuffer();
  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(3, 7, "FIND");
  display.drawRFrame(4, 11, 120, 28, 5);
  display.setFont(u8g2_font_ncenB14_tr);
  drawCentered(32, colorLabels[matchTarget]);
  display.setFont(u8g2_font_5x7_tr);
  drawText(4, 48, "SEE: %s", colorLabels[detected]);
  display.drawFrame(1, 51, 126, 6);
  display.drawBox(2, 52, holdWidth, 4);
  display.drawFrame(1, 58, 126, 6);
  display.drawBox(2, 59, (int)(timeLeft * 124 / matchDurationMs), 4);
  drawScore(scoreText);
  display.sendBuffer();
}

bool thereminOn = true;
int lastFrequency = 0;
float thereminPhase = 0;

void thereminInit() {
  thereminOn = true;
  lastFrequency = 0;
}

void thereminUpdate() {
  if (buttonPressedEvent) {
    thereminOn = !thereminOn;
  }
  readSensor();
  int lux = constrain((int)readLux(), 0, 600);
  int frequency = map(lux, 0, 600, 200, 2000) + stickX / 8;
  frequency = constrain(frequency, 100, 4000);

  if (thereminOn) {
    if (abs(frequency - lastFrequency) > 8) {
      startTone(frequency);
      lastFrequency = frequency;
    }
    digitalWrite(ledPin, HIGH);
    thereminPhase += 0.45;
  } else {
    stopTone();
    lastFrequency = 0;
    digitalWrite(ledPin, LOW);
  }

  display.clearBuffer();
  drawHeader("THEREMIN", thereminOn ? "SOUND" : "MUTED");
  float waveSpeed = 0.05 + frequency / 2000.0 * 0.35;
  int previousY = 28;
  for (int x = 0; x < screenWidth; x++) {
    int y = 28 + (thereminOn ? (int)(11 * sin(x * waveSpeed + thereminPhase)) : 0);
    if (x > 0) {
      display.drawLine(x - 1, previousY, x, y);
    }
    previousY = y;
  }
  display.drawFrame(1, 44, 126, 7);
  display.drawBox(2, 45, map(lux, 0, 600, 0, 124), 5);
  display.setFont(u8g2_font_5x7_tr);
  drawText(2, 62, "%d Hz", frequency);
  char luxText[16];
  snprintf(luxText, sizeof(luxText), "%d lx", lux);
  display.drawStr(screenWidth - display.getStrWidth(luxText) - 2, 62, luxText);
  display.sendBuffer();
}

const int torchModeCount = 4;
const char* torchModeNames[] = {"STEADY", "STROBE", "SOS", "PULSE"};
const int sosPattern[] = {1, 1, 1, 1, 1, 3, 3, 1, 3, 1, 3, 3, 1, 1, 1, 1, 1, 7};
const int sosPatternLength = 18;
const int sosUnitMs = 150;
bool torchOn = true;
int torchMode = 0;
int torchLevel = 255;
int torchSosIndex = 0;
unsigned long torchTimer = 0;

void torchInit() {
  torchOn = true;
  torchSosIndex = 0;
  torchTimer = millis();
}

void torchUpdate() {
  if (buttonPressedEvent) {
    torchOn = !torchOn;
    beep(torchOn ? 1500 : 900, 25);
  }
  if (stickEventX != 0) {
    torchMode = (torchMode + stickEventX + torchModeCount) % torchModeCount;
    torchSosIndex = 0;
    torchTimer = millis();
    beep(1100, 10);
  }
  if (stickEventY != 0) {
    torchLevel = constrain(torchLevel - stickEventY * 25, 15, 255);
  }

  int output = 0;
  if (torchOn) {
    if (torchMode == 0) {
      output = torchLevel;
    } else if (torchMode == 1) {
      output = ((millis() / 80) % 2 == 0) ? torchLevel : 0;
    } else if (torchMode == 2) {
      if (millis() - torchTimer >= (unsigned long)(sosPattern[torchSosIndex] * sosUnitMs)) {
        torchSosIndex = (torchSosIndex + 1) % sosPatternLength;
        torchTimer = millis();
      }
      output = (torchSosIndex % 2 == 0) ? torchLevel : 0;
    } else {
      float wave = (sin((millis() % 2000) / 2000.0 * TWO_PI - HALF_PI) + 1.0) / 2.0;
      output = (int)(torchLevel * wave);
    }
  }
  setTorch(output);
  digitalWrite(ledPin, output > 0 ? HIGH : LOW);

  const int bulbX = 30;
  const int bulbY = 33;
  display.clearBuffer();
  drawHeader("TORCH", torchModeNames[torchMode]);
  if (output > 0) {
    display.drawDisc(bulbX, bulbY, 11);
    int rayLength = 3 + output / 60;
    for (int ray = 0; ray < 8; ray++) {
      if (ray == 2) {
        continue;
      }
      float angle = ray * PI / 4;
      display.drawLine(bulbX + cos(angle) * 15, bulbY + sin(angle) * 15, bulbX + cos(angle) * (15 + rayLength), bulbY + sin(angle) * (15 + rayLength));
    }
  } else {
    display.drawCircle(bulbX, bulbY, 11);
  }
  display.drawBox(bulbX - 4, bulbY + 12, 9, 4);
  display.drawBox(bulbX - 3, bulbY + 16, 7, 2);

  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(64, 22, "BRIGHTNESS");
  display.drawFrame(64, 25, 58, 8);
  display.drawBox(66, 27, torchLevel * 54 / 255, 4);
  display.setFont(u8g2_font_ncenB14_tr);
  display.drawStr(64, 54, torchOn ? "ON" : "OFF");
  display.setFont(u8g2_font_4x6_tr);
  drawCentered(63, "L/R MODE  U/D LEVEL");
  display.sendBuffer();
}

bool stopwatchRunning = false;
unsigned long stopwatchStart = 0;
unsigned long stopwatchElapsed = 0;
unsigned long lapTimes[3];
int lapCount = 0;
int lapNumber = 0;

void formatTime(unsigned long milliseconds, char* buffer, size_t size) {
  unsigned long minutes = milliseconds / 60000;
  unsigned long seconds = (milliseconds / 1000) % 60;
  unsigned long hundredths = (milliseconds / 10) % 100;
  snprintf(buffer, size, "%02lu:%02lu.%02lu", minutes, seconds, hundredths);
}

void stopwatchInit() {
  stopwatchRunning = false;
  stopwatchElapsed = 0;
  lapCount = 0;
  lapNumber = 0;
}

void stopwatchUpdate() {
  if (buttonPressedEvent) {
    if (stopwatchRunning) {
      stopwatchElapsed += millis() - stopwatchStart;
      stopwatchRunning = false;
      beep(800, 30);
    } else {
      stopwatchStart = millis();
      stopwatchRunning = true;
      beep(1400, 30);
    }
  }
  unsigned long total = stopwatchRunning ? stopwatchElapsed + millis() - stopwatchStart : stopwatchElapsed;
  if (stickEventY < 0 && stopwatchRunning) {
    lapTimes[2] = lapTimes[1];
    lapTimes[1] = lapTimes[0];
    lapTimes[0] = total;
    lapCount = min(lapCount + 1, 3);
    lapNumber++;
    beep(1800, 15);
    flashLed(80);
  }
  if (stickEventY > 0 && !stopwatchRunning) {
    stopwatchElapsed = 0;
    total = 0;
    lapCount = 0;
    lapNumber = 0;
    beep(500, 30);
  }

  char timeText[16];
  char minutesSeconds[6];
  formatTime(total, timeText, sizeof(timeText));
  strncpy(minutesSeconds, timeText, 5);
  minutesSeconds[5] = '\0';

  display.clearBuffer();
  drawHeader("STOPWATCH", stopwatchRunning ? "RUN" : "STOP");
  display.setFont(u8g2_font_logisoso20_tr);
  display.drawStr(8, 36, minutesSeconds);
  int secondsWidth = display.getStrWidth(minutesSeconds);
  display.setFont(u8g2_font_helvB10_tr);
  display.drawStr(8 + secondsWidth + 3, 36, timeText + 5);
  display.setFont(u8g2_font_5x7_tr);
  for (int lap = 0; lap < lapCount; lap++) {
    char lapText[16];
    formatTime(lapTimes[lap], lapText, sizeof(lapText));
    drawText(8, 46 + lap * 8, "LAP %d  %s", lapNumber - lap, lapText);
  }
  if (lapCount == 0) {
    display.setFont(u8g2_font_4x6_tr);
    display.drawStr(8, 56, "UP: LAP   DOWN: RESET");
  }
  display.sendBuffer();
}

const int diceSidesOptions[] = {6, 20, 100, 2};
const char* diceNames[] = {"D6", "D20", "D100", "COIN"};
const int diceOptionCount = 4;
const int dicePipMasks[] = {0x000, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};
int diceOption = 0;
int diceValue = 1;
bool diceRolling = false;
unsigned long diceRollEnd = 0;
unsigned long diceNextTick = 0;

void diceInit() {
  diceOption = 0;
  diceValue = 1;
  diceRolling = false;
}

void diceUpdate() {
  int sides = diceSidesOptions[diceOption];
  if (stickEventX != 0 && !diceRolling) {
    diceOption = (diceOption + stickEventX + diceOptionCount) % diceOptionCount;
    sides = diceSidesOptions[diceOption];
    diceValue = 1;
    beep(1000, 10);
  }
  if (buttonPressedEvent && !diceRolling) {
    diceRolling = true;
    diceRollEnd = millis() + 900;
    diceNextTick = 0;
  }
  if (diceRolling) {
    if (millis() >= diceNextTick) {
      diceValue = random(1, sides + 1);
      diceNextTick = millis() + 60 + (millis() + 400 > diceRollEnd ? 80 : 0);
      beep(700 + random(500), 5);
    }
    if (millis() >= diceRollEnd) {
      diceRolling = false;
      beep(1600, 40);
      flashLed(150);
    }
  }

  display.clearBuffer();
  drawHeader("DICE", diceNames[diceOption]);
  if (sides == 6) {
    display.drawRFrame(44, 14, 40, 40, 7);
    for (int index = 0; index < 9; index++) {
      if (dicePipMasks[diceValue] & (1 << index)) {
        display.drawDisc(54 + (index % 3) * 10, 24 + (index / 3) * 10, 3);
      }
    }
  } else if (sides == 2) {
    display.drawCircle(64, 34, 20);
    display.drawCircle(64, 34, 17);
    display.setFont(u8g2_font_ncenB14_tr);
    drawCentered(40, diceValue == 1 ? "H" : "T");
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(61, diceValue == 1 ? "HEADS" : "TAILS");
  } else {
    char numberText[8];
    snprintf(numberText, sizeof(numberText), "%d", diceValue);
    display.drawRFrame(30, 14, 68, 40, 7);
    display.setFont(u8g2_font_logisoso20_tr);
    drawCentered(44, numberText);
  }
  display.setFont(u8g2_font_4x6_tr);
  if (sides != 2) {
    drawCentered(63, "L/R TYPE   PRESS ROLL");
  }
  display.sendBuffer();
}

const int pianoNoteCount = 8;
const int pianoFrequencies[] = {262, 294, 330, 349, 392, 440, 494, 523};
const char* pianoNames[] = {"C", "D", "E", "F", "G", "A", "B", "C"};
int pianoSelected = 0;
int pianoOctave = 0;
unsigned long pianoNoteEnd = 0;

void pianoInit() {
  pianoSelected = 0;
  pianoOctave = 0;
  pianoNoteEnd = 0;
}

void pianoUpdate() {
  if (stickEventX != 0) {
    pianoSelected = constrain(pianoSelected + stickEventX, 0, pianoNoteCount - 1);
  }
  if (stickEventY != 0) {
    pianoOctave = constrain(pianoOctave - stickEventY, -1, 1);
  }
  int frequency = pianoFrequencies[pianoSelected];
  if (pianoOctave > 0) {
    frequency *= 2;
  }
  if (pianoOctave < 0) {
    frequency /= 2;
  }
  if (buttonPressedEvent) {
    startTone(frequency);
    pianoNoteEnd = millis() + 300;
    flashLed(120);
  }
  if (continuousTone && millis() >= pianoNoteEnd) {
    stopTone();
  }
  bool playing = millis() < pianoNoteEnd;

  char octaveText[10];
  snprintf(octaveText, sizeof(octaveText), "OCT %d", 4 + pianoOctave);
  display.clearBuffer();
  drawHeader("PIANO", octaveText);
  display.setFont(u8g2_font_ncenB14_tr);
  drawText(8, 28, "%s%d", pianoNames[pianoSelected], 4 + pianoOctave + (pianoSelected == 7 ? 1 : 0));
  display.setFont(u8g2_font_6x10_tf);
  drawText(84, 26, "%d Hz", frequency);

  const int keyLeft = 8;
  const int keyWidth = 14;
  for (int key = 0; key < pianoNoteCount; key++) {
    display.drawFrame(keyLeft + key * keyWidth, 32, keyWidth + 1, 31);
  }
  for (int key = 0; key < pianoNoteCount - 1; key++) {
    if (key != 2 && key != 6) {
      display.drawBox(keyLeft + (key + 1) * keyWidth - 3, 32, 7, 18);
    }
  }
  display.drawBox(keyLeft + pianoSelected * keyWidth + 3, 54, 9, 6);
  if (playing) {
    display.setDrawColor(2);
    display.drawBox(keyLeft + pianoSelected * keyWidth + 1, 33, keyWidth - 1, 29);
    display.setDrawColor(1);
  }
  display.sendBuffer();
}

int metronomeBpm = 100;
bool metronomeRunning = false;
unsigned long metronomeStart = 0;
long metronomeLastBeat = -1;
int metronomeBeatInBar = 0;

void metronomeInit() {
  metronomeRunning = false;
  metronomeLastBeat = -1;
  metronomeBeatInBar = 0;
}

void metronomeUpdate() {
  if (stickEventY != 0) {
    metronomeBpm = constrain(metronomeBpm - stickEventY, 40, 240);
  }
  if (stickEventX != 0) {
    metronomeBpm = constrain(metronomeBpm + stickEventX * 10, 40, 240);
  }
  if (buttonPressedEvent) {
    metronomeRunning = !metronomeRunning;
    metronomeStart = millis();
    metronomeLastBeat = -1;
  }

  unsigned long beatMs = 60000UL / metronomeBpm;
  float angle = 0;
  if (metronomeRunning) {
    unsigned long elapsed = millis() - metronomeStart;
    long beatIndex = elapsed / beatMs;
    if (beatIndex != metronomeLastBeat) {
      metronomeLastBeat = beatIndex;
      metronomeBeatInBar = beatIndex % 4;
      beep(metronomeBeatInBar == 0 ? 1600 : 1000, 12);
      flashLed(60);
    }
    float phase = (elapsed % (2 * beatMs)) / (float)(2 * beatMs);
    angle = 0.6 * cos(TWO_PI * phase);
  }

  display.clearBuffer();
  drawHeader("METRONOME", metronomeRunning ? "RUN" : "STOP");
  display.setFont(u8g2_font_logisoso20_tr);
  drawText(4, 38, "%d", metronomeBpm);
  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(4, 48, "BPM");
  for (int beat = 0; beat < 4; beat++) {
    if (metronomeRunning && beat == metronomeBeatInBar) {
      display.drawDisc(10 + beat * 16, 57, 4);
    } else {
      display.drawCircle(10 + beat * 16, 57, 4);
    }
  }
  const int pivotX = 104;
  const int pivotY = 58;
  drawTriangleOutline(88, 63, 120, 63, pivotX, 12);
  float ratio = map(metronomeBpm, 40, 240, 90, 35) / 100.0;
  int tipX = pivotX + sin(angle) * 40;
  int tipY = pivotY - cos(angle) * 40;
  int weightX = pivotX + sin(angle) * 40 * ratio;
  int weightY = pivotY - cos(angle) * 40 * ratio;
  display.drawLine(pivotX, pivotY, tipX, tipY);
  display.drawLine(pivotX + 1, pivotY, tipX + 1, tipY);
  display.drawBox(weightX - 3, weightY - 2, 7, 5);
  display.sendBuffer();
}

const int gridColumns = 16;
const int gridRows = 8;
const int cellSize = 8;
const int gridLeft = 0;
const int gridTop = 0;
const int maxSnakeLength = gridColumns * gridRows;
int snakeX[maxSnakeLength];
int snakeY[maxSnakeLength];
int snakeLength = 3;
int snakeDirectionX = 1;
int snakeDirectionY = 0;
int snakeMovedX = 1;
int snakeMovedY = 0;
int foodX = 0;
int foodY = 0;
int snakeScore = 0;
int snakeBest = 0;
bool snakeOver = false;
unsigned long snakeLastMove = 0;

bool snakeHits(int x, int y, int count) {
  for (int index = 0; index < count; index++) {
    if (snakeX[index] == x && snakeY[index] == y) {
      return true;
    }
  }
  return false;
}

void snakePlaceFood() {
  do {
    foodX = random(gridColumns);
    foodY = random(gridRows);
  } while (snakeHits(foodX, foodY, snakeLength));
}

void snakeInit() {
  snakeLength = 3;
  for (int index = 0; index < snakeLength; index++) {
    snakeX[index] = 8 - index;
    snakeY[index] = 3;
  }
  snakeDirectionX = 1;
  snakeDirectionY = 0;
  snakeMovedX = 1;
  snakeMovedY = 0;
  snakeScore = 0;
  snakeOver = false;
  snakeLastMove = millis();
  snakePlaceFood();
}

void snakeUpdate() {
  if (snakeOver) {
    drawGameOver("SNAKE", snakeScore, snakeBest);
    if (buttonPressedEvent) {
      snakeInit();
    }
    return;
  }

  if (stickUp() && snakeMovedY == 0) {
    snakeDirectionX = 0;
    snakeDirectionY = -1;
  } else if (stickDown() && snakeMovedY == 0) {
    snakeDirectionX = 0;
    snakeDirectionY = 1;
  } else if (stickLeft() && snakeMovedX == 0) {
    snakeDirectionX = -1;
    snakeDirectionY = 0;
  } else if (stickRight() && snakeMovedX == 0) {
    snakeDirectionX = 1;
    snakeDirectionY = 0;
  }

  int stepMs = max(80, 200 - snakeScore * 6);
  if (millis() - snakeLastMove >= (unsigned long)stepMs) {
    snakeLastMove = millis();
    int newX = (snakeX[0] + snakeDirectionX + gridColumns) % gridColumns;
    int newY = (snakeY[0] + snakeDirectionY + gridRows) % gridRows;
    bool eats = (newX == foodX && newY == foodY);
    int checkLength = eats ? snakeLength : snakeLength - 1;

    if (snakeHits(newX, newY, checkLength)) {
      snakeOver = true;
      if (snakeScore > snakeBest) {
        snakeBest = snakeScore;
      }
      playGameOverTone();
      return;
    }

    if (eats) {
      snakeLength++;
      snakeScore++;
      beep(1500, 25);
      flashLed(100);
    }
    for (int index = snakeLength - 1; index > 0; index--) {
      snakeX[index] = snakeX[index - 1];
      snakeY[index] = snakeY[index - 1];
    }
    snakeX[0] = newX;
    snakeY[0] = newY;
    snakeMovedX = snakeDirectionX;
    snakeMovedY = snakeDirectionY;
    if (eats) {
      snakePlaceFood();
    }
  }

  char scoreText[16];
  snprintf(scoreText, sizeof(scoreText), "%d", snakeScore);
  display.clearBuffer();
  for (int index = 0; index < snakeLength; index++) {
    int cellX = gridLeft + snakeX[index] * cellSize;
    int cellY = gridTop + snakeY[index] * cellSize;
    display.drawBox(cellX + 1, cellY + 1, cellSize - 2, cellSize - 2);
    if (index + 1 < snakeLength) {
      int deltaX = snakeX[index + 1] - snakeX[index];
      int deltaY = snakeY[index + 1] - snakeY[index];
      if (deltaY == 0 && abs(deltaX) == 1) {
        display.drawBox(cellX + (deltaX > 0 ? cellSize - 1 : -1), cellY + 1, 2, cellSize - 2);
      } else if (deltaX == 0 && abs(deltaY) == 1) {
        display.drawBox(cellX + 1, cellY + (deltaY > 0 ? cellSize - 1 : -1), cellSize - 2, 2);
      } else {
        int otherX = gridLeft + snakeX[index + 1] * cellSize;
        int otherY = gridTop + snakeY[index + 1] * cellSize;
        if (abs(deltaX) > 1) {
          display.drawBox(deltaX > 0 ? cellX : cellX + cellSize - 1, cellY + 1, 1, cellSize - 2);
          display.drawBox(deltaX > 0 ? otherX + cellSize - 1 : otherX, otherY + 1, 1, cellSize - 2);
        } else {
          display.drawBox(cellX + 1, deltaY > 0 ? cellY : cellY + cellSize - 1, cellSize - 2, 1);
          display.drawBox(otherX + 1, deltaY > 0 ? otherY + cellSize - 1 : otherY, cellSize - 2, 1);
        }
      }
    }
  }
  int headX = gridLeft + snakeX[0] * cellSize;
  int headY = gridTop + snakeY[0] * cellSize;
  display.setDrawColor(0);
  int frontX = headX + 3 + snakeMovedX * 2;
  int frontY = headY + 3 + snakeMovedY * 2;
  display.drawPixel(frontX + abs(snakeMovedY), frontY + abs(snakeMovedX));
  display.drawPixel(frontX - abs(snakeMovedY), frontY - abs(snakeMovedX));
  display.setDrawColor(1);
  display.drawFrame(gridLeft + foodX * cellSize + 1, gridTop + foodY * cellSize + 1, cellSize - 2, cellSize - 2);
  drawScore(scoreText);
  display.sendBuffer();
}

const int pongTop = 0;
const int paddleHeight = 14;
const int paddleWidth = 3;
const int paddleX = 5;
const int ballSize = 3;
float ballX = 64;
float ballY = 36;
float ballVelocityX = 2.0;
float ballVelocityY = 1.4;
float paddleY = 30;
int pongScore = 0;
int pongBest = 0;
bool pongOver = false;

void pongServe() {
  ballX = 64;
  ballY = 36;
  ballVelocityX = 2.0;
  ballVelocityY = random(2) ? 1.4 : -1.4;
}

void pongInit() {
  pongScore = 0;
  pongOver = false;
  paddleY = 30;
  pongServe();
}

void pongUpdate() {
  if (pongOver) {
    drawGameOver("PONG", pongScore, pongBest);
    if (buttonPressedEvent) {
      pongInit();
    }
    return;
  }

  if (abs(stickY) > joystickDeadZone) {
    paddleY += stickY / 300.0;
  }
  paddleY = constrain(paddleY, (float)pongTop, (float)(screenHeight - paddleHeight));

  ballX += ballVelocityX;
  ballY += ballVelocityY;

  if (ballY < pongTop) {
    ballY = pongTop;
    ballVelocityY = -ballVelocityY;
  }
  if (ballY > screenHeight - ballSize) {
    ballY = screenHeight - ballSize;
    ballVelocityY = -ballVelocityY;
  }
  if (ballX > screenWidth - ballSize - 3) {
    ballX = screenWidth - ballSize - 3;
    ballVelocityX = -ballVelocityX;
  }

  if (ballVelocityX < 0 && ballX <= paddleX + paddleWidth) {
    bool touching = ballY + ballSize >= paddleY && ballY <= paddleY + paddleHeight;
    if (touching) {
      ballX = paddleX + paddleWidth;
      ballVelocityX = min(-ballVelocityX * 1.05f, 6.0f);
      float offset = (ballY + ballSize / 2.0 - (paddleY + paddleHeight / 2.0)) / (paddleHeight / 2.0);
      ballVelocityY = offset * 2.5;
      if (fabs(ballVelocityY) < 0.5) {
        ballVelocityY = ballVelocityY < 0 ? -0.5 : 0.5;
      }
      pongScore++;
      beep(1000, 15);
      flashLed(60);
    } else if (ballX < 0) {
      pongOver = true;
      if (pongScore > pongBest) {
        pongBest = pongScore;
      }
      playGameOverTone();
      return;
    }
  }

  char scoreText[16];
  snprintf(scoreText, sizeof(scoreText), "HITS %d", pongScore);
  display.clearBuffer();
  for (int y = pongTop; y < screenHeight; y += 4) {
    display.drawVLine(63, y, 2);
  }
  display.drawBox(screenWidth - 2, pongTop, 2, screenHeight - pongTop);
  display.drawRBox(paddleX, (int)paddleY, paddleWidth, paddleHeight, 1);
  display.drawBox((int)ballX, (int)ballY, ballSize, ballSize);
  drawScore(scoreText);
  display.sendBuffer();
}

const int brickRows = 4;
const int brickColumns = 10;
const int brickWidth = 12;
const int brickPitchY = 6;
const int brickLeft = 4;
const int brickTop = 10;
const int breakPaddleWidth = 20;
const int breakPaddleY = 60;
bool brickAlive[brickRows][brickColumns];
float breakBallX = 0;
float breakBallY = 0;
float breakVelocityX = 0;
float breakVelocityY = 0;
float breakPaddleX = 54;
int breakScore = 0;
int breakBest = 0;
int breakLives = 3;
int breakLevel = 1;
int bricksLeft = 0;
bool breakLaunched = false;
bool breakOver = false;

void breakoutBuildBricks() {
  for (int row = 0; row < brickRows; row++) {
    for (int column = 0; column < brickColumns; column++) {
      brickAlive[row][column] = true;
    }
  }
  bricksLeft = brickRows * brickColumns;
}

void breakoutInit() {
  breakScore = 0;
  breakLives = 3;
  breakLevel = 1;
  breakLaunched = false;
  breakOver = false;
  breakPaddleX = 54;
  breakoutBuildBricks();
}

void breakoutUpdate() {
  if (breakOver) {
    drawGameOver("BREAKOUT", breakScore, breakBest);
    if (buttonPressedEvent) {
      breakoutInit();
    }
    return;
  }

  if (abs(stickX) > joystickDeadZone) {
    breakPaddleX += stickX / 250.0;
  }
  breakPaddleX = constrain(breakPaddleX, 1.0f, (float)(screenWidth - 1 - breakPaddleWidth));

  float speed = 2.2 + 0.25 * (breakLevel - 1);
  if (!breakLaunched) {
    breakBallX = breakPaddleX + breakPaddleWidth / 2 - 1;
    breakBallY = breakPaddleY - ballSize - 1;
    if (buttonPressedEvent) {
      breakLaunched = true;
      breakVelocityX = random(2) ? 1.3 : -1.3;
      breakVelocityY = -speed;
      beep(1200, 15);
    }
  } else {
    float previousCenterY = breakBallY + 1.5;
    breakBallX += breakVelocityX;
    breakBallY += breakVelocityY;

    if (breakBallX < 1) {
      breakBallX = 1;
      breakVelocityX = -breakVelocityX;
    }
    if (breakBallX > screenWidth - 1 - ballSize) {
      breakBallX = screenWidth - 1 - ballSize;
      breakVelocityX = -breakVelocityX;
    }
    if (breakBallY < 0) {
      breakBallY = 0;
      breakVelocityY = -breakVelocityY;
    }

    bool overPaddle = breakBallX + ballSize >= breakPaddleX && breakBallX <= breakPaddleX + breakPaddleWidth;
    if (breakVelocityY > 0 && overPaddle && breakBallY + ballSize >= breakPaddleY && breakBallY + ballSize <= breakPaddleY + 4) {
      breakBallY = breakPaddleY - ballSize;
      float offset = (breakBallX + 1.5 - (breakPaddleX + breakPaddleWidth / 2.0)) / (breakPaddleWidth / 2.0);
      breakVelocityX = offset * 2.8;
      if (fabs(breakVelocityX) < 0.4) {
        breakVelocityX = breakVelocityX < 0 ? -0.4 : 0.4;
      }
      breakVelocityY = -speed;
      beep(800, 10);
    }

    float centerBallX = breakBallX + 1.5;
    float centerBallY = breakBallY + 1.5;
    if (centerBallX >= brickLeft && centerBallY >= brickTop) {
      int column = (int)(centerBallX - brickLeft) / brickWidth;
      int row = (int)(centerBallY - brickTop) / brickPitchY;
      if (column < brickColumns && row < brickRows && brickAlive[row][column]) {
        brickAlive[row][column] = false;
        bricksLeft--;
        breakScore += 10 * (brickRows - row);
        int previousRow = (int)(previousCenterY - brickTop) / brickPitchY;
        if (previousCenterY < brickTop || previousRow != row) {
          breakVelocityY = -breakVelocityY;
        } else {
          breakVelocityX = -breakVelocityX;
        }
        beep(900 + row * 120, 8);
        flashLed(40);
      }
    }

    if (breakBallY > screenHeight) {
      breakLives--;
      breakLaunched = false;
      if (breakLives <= 0) {
        breakOver = true;
        if (breakScore > breakBest) {
          breakBest = breakScore;
        }
        playGameOverTone();
        return;
      }
      beep(300, 150);
    }
    if (bricksLeft == 0) {
      breakLevel++;
      breakLaunched = false;
      breakoutBuildBricks();
      beep(1000, 60);
      beep(1400, 60);
      beep(1800, 100);
    }
  }

  char scoreText[16];
  snprintf(scoreText, sizeof(scoreText), "%d  LV%d", breakScore, breakLevel);
  display.clearBuffer();
  for (int row = 0; row < brickRows; row++) {
    for (int column = 0; column < brickColumns; column++) {
      if (!brickAlive[row][column]) {
        continue;
      }
      int x = brickLeft + column * brickWidth;
      int y = brickTop + row * brickPitchY;
      if (row % 2 == 0) {
        display.drawBox(x, y, brickWidth - 1, 5);
      } else {
        display.drawFrame(x, y, brickWidth - 1, 5);
        display.drawHLine(x + 2, y + 2, brickWidth - 5);
      }
    }
  }
  display.drawRBox((int)breakPaddleX, breakPaddleY, breakPaddleWidth, 3, 1);
  display.drawBox((int)breakBallX, (int)breakBallY, ballSize, ballSize);
  display.setDrawColor(0);
  display.drawBox(0, 0, breakLives * 6 + 4, 8);
  display.setDrawColor(1);
  for (int life = 0; life < breakLives; life++) {
    display.drawBox(2 + life * 6, 1, 4, 5);
  }
  drawScore(scoreText);
  if (!breakLaunched && (millis() / 400) % 2 == 0) {
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(52, "PRESS TO LAUNCH");
  }
  display.sendBuffer();
}

const int flappyBirdX = 30;
const int flappyPipeWidth = 14;
const int flappyGapHeight = 34;
const int flappyGroundY = 58;
const int flappyPipeCount = 3;
const int flappyPipeSpacing = 52;
float flappyBirdY = 32;
float flappyVelocity = 0;
float flappyPipeX[flappyPipeCount];
int flappyGapTop[flappyPipeCount];
bool flappyPassed[flappyPipeCount];
float flappyGroundOffset = 0;
float flappyCloudX[2] = {30, 90};
int flappyScore = 0;
int flappyBest = 0;
bool flappyStarted = false;
bool flappyOver = false;

int flappyRandomGap() {
  return random(6, flappyGroundY - flappyGapHeight - 5);
}

void flappyInit() {
  flappyBirdY = 32;
  flappyVelocity = 0;
  flappyScore = 0;
  flappyStarted = false;
  flappyOver = false;
  for (int index = 0; index < flappyPipeCount; index++) {
    flappyPipeX[index] = 128 + index * flappyPipeSpacing;
    flappyGapTop[index] = flappyRandomGap();
    flappyPassed[index] = false;
  }
}

void flappyUpdate() {
  if (flappyOver) {
    drawGameOver("FLAPPY", flappyScore, flappyBest);
    if (buttonPressedEvent) {
      flappyInit();
    }
    return;
  }

  bool flap = buttonPressedEvent || stickEventY < 0;
  float speed = 1.6 + min(flappyScore * 0.04f, 1.0f);
  if (!flappyStarted) {
    flappyBirdY = 32 + 3 * sin(millis() / 200.0);
    if (flap) {
      flappyStarted = true;
      flappyVelocity = -3.0;
      beep(1200, 8);
    }
  } else {
    if (flap) {
      flappyVelocity = -3.0;
      beep(1200, 8);
    }
    flappyVelocity += 0.32;
    flappyBirdY += flappyVelocity;
    flappyGroundOffset += speed;
    if (flappyBirdY < 5) {
      flappyBirdY = 5;
      flappyVelocity = 0;
    }

    float farthest = 0;
    for (int index = 0; index < flappyPipeCount; index++) {
      if (flappyPipeX[index] > farthest) {
        farthest = flappyPipeX[index];
      }
    }
    for (int index = 0; index < flappyPipeCount; index++) {
      flappyPipeX[index] -= speed;
      if (flappyPipeX[index] + flappyPipeWidth < 0) {
        flappyPipeX[index] = farthest + flappyPipeSpacing - speed;
        flappyGapTop[index] = flappyRandomGap();
        flappyPassed[index] = false;
      }
      if (!flappyPassed[index] && flappyPipeX[index] + flappyPipeWidth < flappyBirdX - 4) {
        flappyPassed[index] = true;
        flappyScore++;
        beep(1800, 10);
        flashLed(60);
      }
      bool overlapX = flappyBirdX + 4 > flappyPipeX[index] && flappyBirdX - 4 < flappyPipeX[index] + flappyPipeWidth;
      bool outsideGap = flappyBirdY - 4 < flappyGapTop[index] || flappyBirdY + 4 > flappyGapTop[index] + flappyGapHeight;
      if (overlapX && outsideGap) {
        flappyOver = true;
      }
    }
    if (flappyBirdY + 4 >= flappyGroundY) {
      flappyOver = true;
    }
    if (flappyOver) {
      if (flappyScore > flappyBest) {
        flappyBest = flappyScore;
      }
      playGameOverTone();
      return;
    }
  }

  for (int index = 0; index < 2; index++) {
    flappyCloudX[index] -= 0.3;
    if (flappyCloudX[index] < -20) {
      flappyCloudX[index] = 140;
    }
  }

  char scoreText[16];
  snprintf(scoreText, sizeof(scoreText), "SCORE %d", flappyScore);
  display.clearBuffer();
  for (int index = 0; index < 2; index++) {
    int cloudX = (int)flappyCloudX[index];
    int cloudY = 18 + index * 12;
    display.drawHLine(cloudX, cloudY + 4, 14);
    display.drawHLine(cloudX + 3, cloudY + 2, 8);
    display.drawHLine(cloudX + 5, cloudY, 4);
  }
  for (int index = 0; index < flappyPipeCount; index++) {
    int x = (int)flappyPipeX[index];
    int gapTop = flappyGapTop[index];
    int gapBottom = gapTop + flappyGapHeight;
    display.drawFrame(x + 1, 0, flappyPipeWidth - 2, gapTop - 4);
    display.drawBox(x, gapTop - 5, flappyPipeWidth, 5);
    display.drawFrame(x + 1, gapBottom + 5, flappyPipeWidth - 2, flappyGroundY - gapBottom - 5);
    display.drawBox(x, gapBottom, flappyPipeWidth, 5);
    display.drawVLine(x + 4, 1, max(0, gapTop - 6));
    display.drawVLine(x + 4, gapBottom + 6, max(0, flappyGroundY - gapBottom - 7));
  }
  display.drawHLine(0, flappyGroundY, screenWidth);
  for (int x = -((int)flappyGroundOffset % 6); x < screenWidth; x += 6) {
    display.drawLine(x, flappyGroundY + 1, x + 3, flappyGroundY + 5);
  }
  int birdY = (int)flappyBirdY;
  display.drawDisc(flappyBirdX, birdY, 4);
  display.drawTriangle(flappyBirdX + 4, birdY - 1, flappyBirdX + 8, birdY + 1, flappyBirdX + 4, birdY + 2);
  display.setDrawColor(0);
  display.drawPixel(flappyBirdX + 2, birdY - 1);
  display.drawLine(flappyBirdX - 3, birdY + 1, flappyBirdX, birdY + ((millis() / 120) % 2 == 0 ? -1 : 2));
  display.setDrawColor(1);
  if (!flappyStarted) {
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(50, "PRESS TO FLAP");
  }
  drawScore(scoreText);
  display.sendBuffer();
}

const char* dinoSprite[] = {
  "........########",
  "........##.#####",
  "........########",
  "........########",
  "........####....",
  "#.......#####...",
  "#......######...",
  "##....#######.#.",
  "###..##########.",
  ".##############.",
  "..############..",
  "...##########..."
};
const int dinoSpriteRows = 12;
const int dinoGroundY = 56;
const int dinoX = 14;
const int dinoObstacleCount = 3;
const int obstacleWidths[] = {7, 9, 17, 14};
const int obstacleHeights[] = {14, 20, 14, 8};
const int obstacleLifts[] = {0, 0, 0, 10};
float dinoHeight = 0;
float dinoVelocity = 0;
bool dinoDucking = false;
float dinoDistance = 0;
float dinoNextSpawn = 0;
float dinoGroundOffset = 0;
float dinoCloudX = 100;
int dinoBest = 0;
bool dinoOver = false;
float obstacleX[dinoObstacleCount];
int obstacleType[dinoObstacleCount];
bool obstacleActive[dinoObstacleCount];

void dinoInit() {
  dinoHeight = 0;
  dinoVelocity = 0;
  dinoDucking = false;
  dinoDistance = 0;
  dinoNextSpawn = 80;
  dinoOver = false;
  for (int index = 0; index < dinoObstacleCount; index++) {
    obstacleActive[index] = false;
  }
}

void drawCactus(int x, int width, int height) {
  int base = dinoGroundY;
  display.drawBox(x + width / 2 - 1, base - height, 3, height);
  display.drawBox(x, base - height + 6, width / 2, 2);
  display.drawBox(x, base - height + 3, 2, 5);
  display.drawBox(x + width / 2, base - height + 9, width / 2, 2);
  display.drawBox(x + width - 2, base - height + 6, 2, 5);
}

void dinoUpdate() {
  if (dinoOver) {
    drawGameOver("DINO RUN", (int)(dinoDistance / 10), dinoBest);
    if (buttonPressedEvent) {
      dinoInit();
    }
    return;
  }

  bool onGround = dinoHeight <= 0 && dinoVelocity <= 0;
  bool jumpRequest = buttonPressedEvent || stickEventY < 0;
  if (jumpRequest && onGround) {
    dinoVelocity = 6.0;
    beep(900, 8);
  }
  dinoDucking = stickDown() && onGround;
  if (dinoHeight > 0 || dinoVelocity > 0) {
    dinoVelocity -= stickDown() ? 1.2 : 0.6;
    dinoHeight += dinoVelocity;
    if (dinoHeight <= 0) {
      dinoHeight = 0;
      dinoVelocity = 0;
    }
  }

  float speed = 3.0 + min(dinoDistance / 1500.0f, 3.0f);
  dinoDistance += speed;
  dinoGroundOffset += speed;
  dinoCloudX -= 0.4;
  if (dinoCloudX < -20) {
    dinoCloudX = 140;
  }

  if (dinoDistance >= dinoNextSpawn) {
    for (int index = 0; index < dinoObstacleCount; index++) {
      if (!obstacleActive[index]) {
        obstacleActive[index] = true;
        obstacleX[index] = 128;
        obstacleType[index] = (dinoDistance > 400 && random(100) < 25) ? 3 : random(3);
        break;
      }
    }
    dinoNextSpawn = dinoDistance + random(110, 200) + speed * 8;
  }

  int dinoWidth = dinoDucking ? 16 : 14;
  int dinoBoxHeight = dinoDucking ? 8 : 14;
  float dinoBottom = dinoGroundY - dinoHeight;
  float dinoTop = dinoBottom - dinoBoxHeight + 2;
  float dinoLeft = dinoX + 2;
  float dinoRight = dinoX + dinoWidth - 2;

  for (int index = 0; index < dinoObstacleCount; index++) {
    if (!obstacleActive[index]) {
      continue;
    }
    obstacleX[index] -= speed;
    if (obstacleX[index] < -20) {
      obstacleActive[index] = false;
      continue;
    }
    int type = obstacleType[index];
    float obstacleLeft = obstacleX[index] + 1;
    float obstacleRight = obstacleX[index] + obstacleWidths[type] - 1;
    float obstacleBottom = dinoGroundY - obstacleLifts[type];
    float obstacleTop = obstacleBottom - obstacleHeights[type] + 1;
    if (dinoLeft < obstacleRight && dinoRight > obstacleLeft && dinoTop < obstacleBottom && dinoBottom > obstacleTop) {
      dinoOver = true;
    }
  }
  if (dinoOver) {
    int finalScore = (int)(dinoDistance / 10);
    if (finalScore > dinoBest) {
      dinoBest = finalScore;
    }
    playGameOverTone();
    return;
  }

  char scoreText[20];
  snprintf(scoreText, sizeof(scoreText), "HI %d  %d", dinoBest, (int)(dinoDistance / 10));
  display.clearBuffer();
  int cloudX = (int)dinoCloudX;
  display.drawHLine(cloudX, 24, 14);
  display.drawHLine(cloudX + 3, 22, 8);
  display.drawHLine(cloudX + 5, 20, 4);
  display.drawHLine(0, dinoGroundY, screenWidth);
  for (int x = -((int)dinoGroundOffset % 23); x < screenWidth; x += 23) {
    display.drawHLine(x + 5, dinoGroundY + 3, 6);
    display.drawPixel(x + 15, dinoGroundY + 5);
  }
  for (int index = 0; index < dinoObstacleCount; index++) {
    if (!obstacleActive[index]) {
      continue;
    }
    int x = (int)obstacleX[index];
    int type = obstacleType[index];
    if (type == 0) {
      drawCactus(x, 7, 14);
    } else if (type == 1) {
      drawCactus(x, 9, 20);
    } else if (type == 2) {
      drawCactus(x, 7, 14);
      drawCactus(x + 10, 7, 12);
    } else {
      int birdY = dinoGroundY - obstacleLifts[3] - obstacleHeights[3];
      display.drawBox(x + 2, birdY + 3, 10, 3);
      display.drawBox(x, birdY + 2, 3, 2);
      if ((millis() / 150) % 2 == 0) {
        display.drawLine(x + 5, birdY + 3, x + 8, birdY - 1);
      } else {
        display.drawLine(x + 5, birdY + 5, x + 8, birdY + 8);
      }
    }
  }

  int dinoTopLeftY = (int)(dinoGroundY - dinoHeight) - 14;
  if (dinoDucking) {
    int baseY = dinoGroundY - 8;
    display.drawBox(dinoX, baseY, 16, 6);
    display.drawBox(dinoX + 12, baseY - 2, 7, 6);
    display.setDrawColor(0);
    display.drawPixel(dinoX + 16, baseY - 1);
    display.setDrawColor(1);
    display.drawBox(dinoX + 3, baseY + 6, 2, 2);
    display.drawBox(dinoX + 9, baseY + 6, 2, 2);
  } else {
    for (int row = 0; row < dinoSpriteRows; row++) {
      const char* line = dinoSprite[row];
      for (int column = 0; line[column] != '\0'; column++) {
        if (line[column] == '#') {
          display.drawPixel(dinoX + column, dinoTopLeftY + row);
        }
      }
    }
    bool stepOne = (int)(dinoDistance / 12) % 2 == 0;
    int legOne = (dinoHeight > 0 || stepOne) ? 2 : 1;
    int legTwo = (dinoHeight > 0 || !stepOne) ? 2 : 1;
    display.drawBox(dinoX + 5, dinoTopLeftY + 12, 2, legOne);
    display.drawBox(dinoX + 10, dinoTopLeftY + 12, 2, legTwo);
  }
  drawScore(scoreText);
  display.sendBuffer();
}

const int maxBullets = 6;
const int maxEnemies = 7;
const int maxExplosions = 6;
const int starCount = 20;
float shipX = 12;
float shipY = 36;
int shooterLives = 3;
int shooterScore = 0;
int shooterBest = 0;
bool shooterOver = false;
unsigned long shooterInvulnerableUntil = 0;
unsigned long shooterNextSpawn = 0;
float bulletX[maxBullets];
float bulletY[maxBullets];
bool bulletActive[maxBullets];
float enemyX[maxEnemies];
float enemyY[maxEnemies];
float enemyBaseY[maxEnemies];
float enemyPhase[maxEnemies];
int enemyType[maxEnemies];
bool enemyActive[maxEnemies];
float explosionX[maxExplosions];
float explosionY[maxExplosions];
int explosionFrame[maxExplosions];
float starX[starCount];
int starY[starCount];
float starSpeed[starCount];

void shooterExplode(float x, float y) {
  for (int index = 0; index < maxExplosions; index++) {
    if (explosionFrame[index] < 0) {
      explosionX[index] = x;
      explosionY[index] = y;
      explosionFrame[index] = 0;
      return;
    }
  }
}

void shooterInit() {
  shipX = 12;
  shipY = 36;
  shooterLives = 3;
  shooterScore = 0;
  shooterOver = false;
  shooterInvulnerableUntil = 0;
  shooterNextSpawn = millis() + 800;
  for (int index = 0; index < maxBullets; index++) {
    bulletActive[index] = false;
  }
  for (int index = 0; index < maxEnemies; index++) {
    enemyActive[index] = false;
  }
  for (int index = 0; index < maxExplosions; index++) {
    explosionFrame[index] = -1;
  }
  for (int index = 0; index < starCount; index++) {
    starX[index] = random(screenWidth);
    starY[index] = random(screenHeight);
    starSpeed[index] = 0.5 + random(10) / 6.0;
  }
}

void shooterUpdate() {
  if (shooterOver) {
    drawGameOver("STAR FIGHT", shooterScore, shooterBest);
    if (buttonPressedEvent) {
      shooterInit();
    }
    return;
  }

  if (abs(stickX) > joystickDeadZone) {
    shipX += stickX / 500.0;
  }
  if (abs(stickY) > joystickDeadZone) {
    shipY += stickY / 500.0;
  }
  shipX = constrain(shipX, 4.0f, 80.0f);
  shipY = constrain(shipY, 5.0f, 60.0f);

  if (buttonPressedEvent) {
    for (int index = 0; index < maxBullets; index++) {
      if (!bulletActive[index]) {
        bulletActive[index] = true;
        bulletX[index] = shipX + 9;
        bulletY[index] = shipY;
        beep(1800, 6);
        break;
      }
    }
  }

  for (int index = 0; index < maxBullets; index++) {
    if (bulletActive[index]) {
      bulletX[index] += 5;
      if (bulletX[index] > screenWidth) {
        bulletActive[index] = false;
      }
    }
  }

  if (millis() >= shooterNextSpawn) {
    for (int index = 0; index < maxEnemies; index++) {
      if (!enemyActive[index]) {
        enemyActive[index] = true;
        enemyX[index] = 130;
        enemyBaseY[index] = random(8, 58);
        enemyY[index] = enemyBaseY[index];
        enemyPhase[index] = 0;
        enemyType[index] = random(3);
        break;
      }
    }
    shooterNextSpawn = millis() + max(450, 1300 - shooterScore * 6);
  }

  for (int index = 0; index < maxEnemies; index++) {
    if (!enemyActive[index]) {
      continue;
    }
    enemyX[index] -= 0.9 + shooterScore / 500.0;
    if (enemyType[index] == 1) {
      enemyPhase[index] += 0.12;
      enemyY[index] = enemyBaseY[index] + 9 * sin(enemyPhase[index]);
    } else if (enemyType[index] == 2 && enemyX[index] > shipX + 14) {
      enemyY[index] += (shipY > enemyY[index]) ? 0.5 : -0.5;
    }
    if (enemyX[index] < -10) {
      enemyActive[index] = false;
      continue;
    }
    for (int bullet = 0; bullet < maxBullets; bullet++) {
      if (!bulletActive[bullet]) {
        continue;
      }
      bool hit = bulletX[bullet] + 4 > enemyX[index] && bulletX[bullet] < enemyX[index] + 9 &&
                 bulletY[bullet] > enemyY[index] - 5 && bulletY[bullet] < enemyY[index] + 5;
      if (hit) {
        bulletActive[bullet] = false;
        enemyActive[index] = false;
        shooterScore += 10;
        shooterExplode(enemyX[index] + 4, enemyY[index]);
        beep(500, 12);
        flashLed(50);
        break;
      }
    }
    if (!enemyActive[index]) {
      continue;
    }
    bool crash = shipX + 9 > enemyX[index] && shipX - 3 < enemyX[index] + 9 &&
                 shipY + 4 > enemyY[index] - 4 && shipY - 4 < enemyY[index] + 4;
    if (crash && millis() >= shooterInvulnerableUntil) {
      enemyActive[index] = false;
      shooterExplode(shipX, shipY);
      shooterLives--;
      shooterInvulnerableUntil = millis() + 1500;
      flashLed(200);
      if (shooterLives <= 0) {
        shooterOver = true;
        if (shooterScore > shooterBest) {
          shooterBest = shooterScore;
        }
        playGameOverTone();
        return;
      }
      beep(250, 100);
    }
  }

  for (int index = 0; index < maxExplosions; index++) {
    if (explosionFrame[index] >= 0) {
      explosionFrame[index]++;
      if (explosionFrame[index] > 6) {
        explosionFrame[index] = -1;
      }
    }
  }
  for (int index = 0; index < starCount; index++) {
    starX[index] -= starSpeed[index];
    if (starX[index] < 0) {
      starX[index] = screenWidth - 1;
      starY[index] = random(screenHeight);
    }
  }

  char scoreText[16];
  snprintf(scoreText, sizeof(scoreText), "SC %d", shooterScore);
  display.clearBuffer();
  for (int index = 0; index < starCount; index++) {
    display.drawPixel((int)starX[index], starY[index]);
  }
  for (int index = 0; index < maxBullets; index++) {
    if (bulletActive[index]) {
      display.drawHLine((int)bulletX[index], (int)bulletY[index], 4);
    }
  }
  for (int index = 0; index < maxEnemies; index++) {
    if (!enemyActive[index]) {
      continue;
    }
    int x = (int)enemyX[index];
    int y = (int)enemyY[index];
    if (enemyType[index] == 0) {
      display.drawRFrame(x, y - 3, 9, 7, 2);
      display.drawPixel(x + 3, y);
      display.drawPixel(x + 6, y);
    } else if (enemyType[index] == 1) {
      drawTriangleOutline(x + 9, y - 4, x + 9, y + 4, x, y);
      display.drawPixel(x + 6, y);
    } else {
      display.drawDisc(x + 4, y, 4);
      display.setDrawColor(0);
      display.drawPixel(x + 3, y);
      display.setDrawColor(1);
      display.drawVLine(x + 4, y - 6, 2);
      display.drawVLine(x + 4, y + 5, 2);
    }
  }
  bool visible = millis() >= shooterInvulnerableUntil || (millis() / 80) % 2 == 0;
  if (visible) {
    int x = (int)shipX;
    int y = (int)shipY;
    display.drawTriangle(x, y - 4, x, y + 4, x + 9, y);
    display.drawBox(x - 3, y - 1, 3, 3);
    if ((millis() / 60) % 2 == 0) {
      display.drawHLine(x - 6, y, 3);
    }
  }
  for (int index = 0; index < maxExplosions; index++) {
    if (explosionFrame[index] >= 0) {
      int radius = explosionFrame[index] * 2;
      display.drawCircle((int)explosionX[index], (int)explosionY[index], radius);
      if (explosionFrame[index] > 1) {
        display.drawCircle((int)explosionX[index], (int)explosionY[index], radius - 3);
      }
    }
  }
  display.setDrawColor(0);
  display.drawBox(0, 0, shooterLives * 6 + 4, 8);
  display.setDrawColor(1);
  for (int life = 0; life < shooterLives; life++) {
    display.drawBox(2 + life * 6, 1, 4, 5);
  }
  drawScore(scoreText);
  display.sendBuffer();
}

enum reactionPhaseType { reactionIdle, reactionWaiting, reactionGo, reactionResult, reactionEarly };
int reactionPhase = reactionIdle;
unsigned long reactionTriggerTime = 0;
unsigned long reactionGoTime = 0;
unsigned long reactionLastMs = 0;
unsigned long reactionBestMs = 0;

void reactionInit() {
  reactionPhase = reactionIdle;
  reactionLastMs = 0;
  reactionBestMs = 0;
}

void reactionUpdate() {
  if (reactionPhase == reactionIdle || reactionPhase == reactionResult || reactionPhase == reactionEarly) {
    if (buttonPressedEvent) {
      reactionPhase = reactionWaiting;
      reactionTriggerTime = millis() + random(1500, 5000);
      digitalWrite(ledPin, LOW);
    }
  } else if (reactionPhase == reactionWaiting) {
    if (buttonPressedEvent) {
      reactionPhase = reactionEarly;
      beep(200, 200);
    } else if (millis() >= reactionTriggerTime) {
      reactionPhase = reactionGo;
      reactionGoTime = millis();
      digitalWrite(ledPin, HIGH);
      beep(1800, 20);
    }
  } else if (reactionPhase == reactionGo) {
    if (buttonPressedEvent) {
      reactionLastMs = millis() - reactionGoTime;
      if (reactionBestMs == 0 || reactionLastMs < reactionBestMs) {
        reactionBestMs = reactionLastMs;
      }
      reactionPhase = reactionResult;
      digitalWrite(ledPin, LOW);
      beep(1200, 40);
    }
  }

  char bestText[20] = "";
  if (reactionBestMs > 0) {
    snprintf(bestText, sizeof(bestText), "BEST %lums", reactionBestMs);
  }
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  if (reactionPhase == reactionIdle) {
    drawCentered(34, "PRESS TO START");
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(50, "HIT WHEN THE LED LIGHTS");
  } else if (reactionPhase == reactionWaiting) {
    display.drawCircle(64, 38, 10 + (millis() / 120) % 6);
    display.drawCircle(64, 38, 6);
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(61, "WAIT FOR IT...");
  } else if (reactionPhase == reactionGo) {
    display.drawDisc(64, 38, 18);
    display.setDrawColor(0);
    display.setFont(u8g2_font_ncenB14_tr);
    drawCentered(44, "GO!");
    display.setDrawColor(1);
  } else if (reactionPhase == reactionResult) {
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "%lu ms", reactionLastMs);
    display.drawRFrame(14, 16, 100, 30, 5);
    display.setFont(u8g2_font_ncenB14_tr);
    drawCentered(39, buffer);
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(58, "PRESS TO RETRY");
  } else {
    display.drawRFrame(14, 16, 100, 30, 5);
    display.setFont(u8g2_font_ncenB10_tr);
    drawCentered(36, "TOO EARLY!");
    display.setFont(u8g2_font_5x7_tr);
    drawCentered(58, "PRESS TO RETRY");
  }
  if (reactionBestMs > 0) {
    drawScore(bestText);
  }
  display.sendBuffer();
}

bool canvas[screenWidth * screenHeight];
float cursorX = 64;
float cursorY = 32;
bool penDown = false;
uint16_t sketchBaseline = 0;
unsigned long lastSketchSense = 0;
unsigned long lastSketchClear = 0;
unsigned long sketchToastUntil = 0;
const char* sketchToastText = "";

void sketchClear() {
  memset(canvas, 0, sizeof(canvas));
}

void sketchInit() {
  sketchClear();
  cursorX = 64;
  cursorY = 32;
  penDown = false;
  readSensor();
  sketchBaseline = rawClear;
  lastSketchSense = millis();
  lastSketchClear = millis();
  sketchToastText = "COVER SENSOR TO CLEAR";
  sketchToastUntil = millis() + 2000;
}

void sketchPlot(int x, int y) {
  if (x >= 0 && x < screenWidth && y >= 0 && y < screenHeight) {
    canvas[y * screenWidth + x] = true;
  }
}

void sketchUpdate() {
  if (buttonPressedEvent) {
    penDown = !penDown;
    digitalWrite(ledPin, penDown ? HIGH : LOW);
    beep(penDown ? 1400 : 800, 25);
    sketchToastText = penDown ? "PEN DOWN" : "PEN UP";
    sketchToastUntil = millis() + 800;
  }

  float previousX = cursorX;
  float previousY = cursorY;
  if (abs(stickX) > joystickDeadZone) {
    cursorX += stickX / 400.0;
  }
  if (abs(stickY) > joystickDeadZone) {
    cursorY += stickY / 400.0;
  }
  cursorX = constrain(cursorX, 0.0f, (float)(screenWidth - 1));
  cursorY = constrain(cursorY, 0.0f, (float)(screenHeight - 1));

  if (penDown) {
    int steps = max(abs((int)cursorX - (int)previousX), abs((int)cursorY - (int)previousY));
    if (steps == 0) {
      sketchPlot((int)cursorX, (int)cursorY);
    }
    for (int step = 0; step <= steps && steps > 0; step++) {
      sketchPlot((int)(previousX + (cursorX - previousX) * step / steps), (int)(previousY + (cursorY - previousY) * step / steps));
    }
  }

  if (millis() - lastSketchSense >= 500) {
    lastSketchSense = millis();
    readSensor();
    if (rawClear < sketchBaseline * 0.3 && millis() - lastSketchClear > 1500) {
      sketchClear();
      lastSketchClear = millis();
      beep(400, 100);
      sketchToastText = "CLEARED";
      sketchToastUntil = millis() + 800;
    }
  }

  display.clearBuffer();
  for (int y = 0; y < screenHeight; y++) {
    for (int x = 0; x < screenWidth; x++) {
      if (canvas[y * screenWidth + x]) {
        display.drawPixel(x, y);
      }
    }
  }
  display.setDrawColor(2);
  if (penDown) {
    display.drawBox((int)cursorX - 2, (int)cursorY - 2, 5, 5);
  } else {
    display.drawFrame((int)cursorX - 2, (int)cursorY - 2, 5, 5);
  }
  display.setDrawColor(1);
  if (millis() < sketchToastUntil) {
    display.setFont(u8g2_font_5x7_tr);
    int width = display.getStrWidth(sketchToastText) + 6;
    display.drawBox(0, 56, width, 8);
    display.setDrawColor(0);
    display.drawStr(3, 63, sketchToastText);
    display.setDrawColor(1);
  }
  display.sendBuffer();
}

int settingsRow = 0;

void settingsInit() {
  settingsRow = 0;
}

void settingsUpdate() {
  if (stickEventY != 0) {
    settingsRow = (settingsRow + stickEventY + 3) % 3;
    beep(1200, 8);
  }
  if (settingsRow == 0 && (stickEventX != 0 || buttonPressedEvent)) {
    soundEnabled = !soundEnabled;
    beep(1200, 30);
  } else if (settingsRow == 1 && stickEventX != 0) {
    contrastLevel = constrain(contrastLevel + stickEventX * 32, 31, 255);
    display.setContrast(contrastLevel);
  } else if (settingsRow == 2 && buttonPressedEvent) {
    calibrateStick();
    beep(1500, 40);
  }

  display.clearBuffer();
  drawHeader("SETTINGS", "INPLACE V2");
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(8, 22, "SOUND");
  display.drawStr(92, 22, soundEnabled ? "ON" : "OFF");
  display.drawStr(8, 37, "CONTRAST");
  int segments = (contrastLevel + 1) / 32;
  for (int segment = 0; segment < 8; segment++) {
    if (segment < segments) {
      display.drawBox(72 + segment * 6, 30, 5, 8);
    } else {
      display.drawFrame(72 + segment * 6, 30, 5, 8);
    }
  }
  display.drawStr(8, 52, "CALIBRATE");
  display.drawStr(92, 52, "PRESS");
  display.setDrawColor(2);
  display.drawRBox(2, 11 + settingsRow * 15, 123, 14, 3);
  display.setDrawColor(1);
  display.setFont(u8g2_font_4x6_tr);
  drawCentered(63, "KEEP STICK CENTERED TO CALIBRATE");
  display.sendBuffer();
}

const int doomMapSize = 16;
const char* doomMap[doomMapSize] = {
  "################",
  "#..............#",
  "#..............#",
  "#..####..####..#",
  "#..#........#..#",
  "#..#........#..#",
  "#..............#",
  "#......##......#",
  "#......##......#",
  "#..............#",
  "#..#........#..#",
  "#..#........#..#",
  "#..####..####..#",
  "#..............#",
  "#..............#",
  "################"
};

const char* doomEnemySprite[16] = {
  "......####......",
  "......####......",
  "......####......",
  "..############..",
  "..############..",
  "..##.######.##..",
  "..##.######.##..",
  "..##.######.##..",
  "..##.######.##..",
  "..##.######.##..",
  ".....######.....",
  ".....##..##.....",
  ".....##..##.....",
  ".....##..##.....",
  ".....##..##.....",
  "...####..####..."
};

const char* doomCorpseSprite[16] = {
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "................",
  "....########....",
  "..############..",
  ".##-########-##.",
  "..############.."
};

const char* doomHealthSprite[16] = {
  "................",
  "................",
  "..############..",
  "..############..",
  "..#####--#####..",
  "..#####--#####..",
  "..##--------##..",
  "..##--------##..",
  "..#####--#####..",
  "..#####--#####..",
  "..############..",
  "..############..",
  "................",
  "................",
  "................",
  "................"
};

const char* doomAmmoSprite[16] = {
  "................",
  "................",
  "................",
  "................",
  "..############..",
  "..#-##-##-##-#..",
  "..#-##-##-##-#..",
  "..#-##-##-##-#..",
  "..#-##-##-##-#..",
  "..#-##-##-##-#..",
  "..#-##-##-##-#..",
  "..############..",
  "................",
  "................",
  "................",
  "................"
};

const char* doomFireballSprite[16] = {
  "................",
  "................",
  "................",
  "................",
  ".....######.....",
  "....########....",
  "...##########...",
  "...####--####...",
  "...####--####...",
  "...##########...",
  "....########....",
  ".....######.....",
  "................",
  "................",
  "................",
  "................"
};

const float doomSpawnPoints[8][2] = {
  {13.5f, 1.5f}, {1.5f, 13.5f}, {13.5f, 13.5f}, {7.5f, 5.5f},
  {7.5f, 10.5f}, {13.5f, 7.5f}, {4.5f, 6.5f}, {10.5f, 6.5f}
};
const int doomSpawnCount = 8;
const float doomPickupPoints[4][2] = {{7.5f, 1.5f}, {13.5f, 7.5f}, {7.5f, 13.5f}, {1.5f, 7.5f}};

enum doomSpriteKind { doomKindEnemy, doomKindCorpse, doomKindHealth, doomKindAmmo, doomKindFireball };

struct DoomEnemy {
  float x;
  float y;
  int health;
  bool alive;
  bool awake;
  unsigned long nextAttackTime;
};

struct DoomPickup {
  float x;
  float y;
  int kind;
  bool active;
};

struct DoomFireball {
  float x;
  float y;
  float velocityX;
  float velocityY;
  bool active;
};

struct DoomSprite {
  int kind;
  float depth;
  int screenX;
};

const int doomMaxEnemies = 7;
const int doomPickupCount = 4;
const int doomMaxFireballs = 5;
const int doomMaxSprites = doomMaxEnemies + doomPickupCount + doomMaxFireballs;

DoomEnemy doomEnemies[doomMaxEnemies];
DoomPickup doomPickups[doomPickupCount];
DoomFireball doomFireballs[doomMaxFireballs];
DoomSprite doomSprites[doomMaxSprites];
float doomZBuffer[screenWidth];
int doomEnemyCount = 0;
float doomPlayerX = 1.5f;
float doomPlayerY = 1.5f;
float doomPlayerAngle = 0.78f;
float doomBobPhase = 0;
float doomBobOffset = 0;
int doomHealth = 100;
int doomAmmo = 40;
int doomKills = 0;
int doomLevel = 1;
int doomBest = 0;
bool doomOver = false;
unsigned long doomLastTime = 0;
unsigned long doomFireCooldownUntil = 0;
unsigned long doomMuzzleUntil = 0;
unsigned long doomDamageUntil = 0;
unsigned long doomBannerUntil = 0;

bool doomIsWall(float x, float y) {
  int cellX = (int)x;
  int cellY = (int)y;
  if (x < 0 || y < 0 || cellX >= doomMapSize || cellY >= doomMapSize) {
    return true;
  }
  return doomMap[cellY][cellX] != '.';
}

bool doomCanStand(float x, float y, float radius) {
  return !doomIsWall(x - radius, y - radius) && !doomIsWall(x + radius, y - radius) &&
         !doomIsWall(x - radius, y + radius) && !doomIsWall(x + radius, y + radius);
}

bool doomLineOfSight(float fromX, float fromY, float toX, float toY) {
  float deltaX = toX - fromX;
  float deltaY = toY - fromY;
  float distance = sqrt(deltaX * deltaX + deltaY * deltaY);
  int steps = (int)(distance / 0.2f) + 1;
  for (int step = 1; step < steps; step++) {
    float fraction = (float)step / steps;
    if (doomIsWall(fromX + deltaX * fraction, fromY + deltaY * fraction)) {
      return false;
    }
  }
  return true;
}

void doomSpawnEnemies() {
  int count = min(2 + doomLevel, doomMaxEnemies);
  doomEnemyCount = 0;
  for (int index = 0; index < doomSpawnCount && doomEnemyCount < count; index++) {
    float x = doomSpawnPoints[index][0];
    float y = doomSpawnPoints[index][1];
    float deltaX = x - doomPlayerX;
    float deltaY = y - doomPlayerY;
    if (deltaX * deltaX + deltaY * deltaY < 16.0f) {
      continue;
    }
    DoomEnemy &enemy = doomEnemies[doomEnemyCount];
    enemy.x = x;
    enemy.y = y;
    enemy.health = 3;
    enemy.alive = true;
    enemy.awake = false;
    enemy.nextAttackTime = millis() + 1500;
    doomEnemyCount++;
  }
}

void doomResetPickups() {
  for (int index = 0; index < doomPickupCount; index++) {
    doomPickups[index].x = doomPickupPoints[index][0];
    doomPickups[index].y = doomPickupPoints[index][1];
    doomPickups[index].kind = (index < 3) ? doomKindHealth : doomKindAmmo;
    doomPickups[index].active = true;
  }
}

void doomInit() {
  doomPlayerX = 1.5f;
  doomPlayerY = 1.5f;
  doomPlayerAngle = 0.78f;
  doomBobPhase = 0;
  doomBobOffset = 0;
  doomHealth = 100;
  doomAmmo = 40;
  doomKills = 0;
  doomLevel = 1;
  doomOver = false;
  doomLastTime = millis();
  doomFireCooldownUntil = 0;
  doomMuzzleUntil = 0;
  doomDamageUntil = 0;
  doomBannerUntil = millis() + 1500;
  for (int index = 0; index < doomMaxFireballs; index++) {
    doomFireballs[index].active = false;
  }
  doomResetPickups();
  doomSpawnEnemies();
}

void doomHurt(int amount) {
  if (doomOver) {
    return;
  }
  doomHealth -= amount;
  doomDamageUntil = millis() + 250;
  flashLed(100);
  if (doomHealth <= 0) {
    doomHealth = 0;
    doomOver = true;
    if (doomKills > doomBest) {
      doomBest = doomKills;
    }
    playGameOverTone();
  } else {
    beep(150, 12);
  }
}

void doomSpawnFireball(float fromX, float fromY) {
  for (int index = 0; index < doomMaxFireballs; index++) {
    if (!doomFireballs[index].active) {
      float deltaX = doomPlayerX - fromX;
      float deltaY = doomPlayerY - fromY;
      float distance = sqrt(deltaX * deltaX + deltaY * deltaY);
      if (distance < 0.01f) {
        return;
      }
      doomFireballs[index].x = fromX;
      doomFireballs[index].y = fromY;
      doomFireballs[index].velocityX = deltaX / distance * 3.4f;
      doomFireballs[index].velocityY = deltaY / distance * 3.4f;
      doomFireballs[index].active = true;
      return;
    }
  }
}

void doomFire(unsigned long now) {
  if (now < doomFireCooldownUntil) {
    return;
  }
  if (doomAmmo <= 0) {
    beep(200, 10);
    return;
  }
  doomAmmo--;
  doomFireCooldownUntil = now + 250;
  doomMuzzleUntil = now + 90;
  beep(180, 8);

  float directionX = cos(doomPlayerAngle);
  float directionY = sin(doomPlayerAngle);
  float wallDepth = doomZBuffer[screenWidth / 2];
  int target = -1;
  float targetDepth = 100.0f;
  for (int index = 0; index < doomEnemyCount; index++) {
    if (!doomEnemies[index].alive) {
      continue;
    }
    float relativeX = doomEnemies[index].x - doomPlayerX;
    float relativeY = doomEnemies[index].y - doomPlayerY;
    float depth = relativeX * directionX + relativeY * directionY;
    float lateral = -relativeX * directionY + relativeY * directionX;
    if (depth > 0.3f && depth < wallDepth && fabs(lateral) < 0.32f && depth < targetDepth) {
      target = index;
      targetDepth = depth;
    }
  }
  if (target >= 0) {
    DoomEnemy &enemy = doomEnemies[target];
    enemy.health -= random(1, 3);
    enemy.awake = true;
    if (enemy.health <= 0) {
      enemy.alive = false;
      doomKills++;
      flashLed(120);
      beep(300, 20);
    }
  }
}

void doomDrawSprite(uint8_t* buffer, const DoomSprite &sprite, int horizon) {
  const char* const* bitmap = doomEnemySprite;
  float scale = 0.9f;
  if (sprite.kind == doomKindCorpse) {
    bitmap = doomCorpseSprite;
  } else if (sprite.kind == doomKindHealth) {
    bitmap = doomHealthSprite;
    scale = 0.4f;
  } else if (sprite.kind == doomKindAmmo) {
    bitmap = doomAmmoSprite;
    scale = 0.4f;
  } else if (sprite.kind == doomKindFireball) {
    bitmap = doomFireballSprite;
    scale = 0.35f;
  }
  int fullHeight = (int)(screenHeight / sprite.depth);
  int size = (int)(fullHeight * scale);
  if (size < 2) {
    return;
  }
  int bottomY = horizon + fullHeight / 2;
  if (sprite.kind == doomKindFireball) {
    bottomY = horizon + size / 2;
  }
  int topY = bottomY - size;
  int leftX = sprite.screenX - size / 2;
  int firstColumn = max(leftX, 0);
  int lastColumn = min(leftX + size, screenWidth);
  int firstRow = max(topY, 0);
  int lastRow = min(bottomY, screenHeight);
  for (int column = firstColumn; column < lastColumn; column++) {
    if (sprite.depth >= doomZBuffer[column]) {
      continue;
    }
    int textureX = (column - leftX) * 16 / size;
    for (int y = firstRow; y < lastRow; y++) {
      int textureY = (y - topY) * 16 / size;
      char pixel = bitmap[textureY][textureX];
      int index = (y >> 3) * screenWidth + column;
      if (pixel == '#') {
        buffer[index] |= (1 << (y & 7));
      } else if (pixel == '-') {
        buffer[index] &= ~(1 << (y & 7));
      }
    }
  }
}

bool doomShade(int level, int x, int y) {
  if (level <= 0) {
    return true;
  }
  if (level == 1) {
    return ((x + y) & 1) == 0;
  }
  if (level == 2) {
    return (x & 1) == 0 && (y & 1) == 0;
  }
  return (x & 3) == 0 && (y & 1) == 0;
}

void doomRenderWorld(uint8_t* buffer, int horizon) {
  float directionX = cos(doomPlayerAngle);
  float directionY = sin(doomPlayerAngle);
  float planeX = -directionY * 0.66f;
  float planeY = directionX * 0.66f;

  for (int column = 0; column < screenWidth; column++) {
    float cameraX = 2.0f * column / screenWidth - 1.0f;
    float rayX = directionX + planeX * cameraX;
    float rayY = directionY + planeY * cameraX;
    int mapX = (int)doomPlayerX;
    int mapY = (int)doomPlayerY;
    float deltaX = (rayX == 0.0f) ? 1e30f : fabs(1.0f / rayX);
    float deltaY = (rayY == 0.0f) ? 1e30f : fabs(1.0f / rayY);
    int stepX = rayX < 0 ? -1 : 1;
    int stepY = rayY < 0 ? -1 : 1;
    float sideX = rayX < 0 ? (doomPlayerX - mapX) * deltaX : (mapX + 1.0f - doomPlayerX) * deltaX;
    float sideY = rayY < 0 ? (doomPlayerY - mapY) * deltaY : (mapY + 1.0f - doomPlayerY) * deltaY;
    int side = 0;
    for (int guard = 0; guard < 32; guard++) {
      if (sideX < sideY) {
        sideX += deltaX;
        mapX += stepX;
        side = 0;
      } else {
        sideY += deltaY;
        mapY += stepY;
        side = 1;
      }
      if (mapX < 0 || mapY < 0 || mapX >= doomMapSize || mapY >= doomMapSize || doomMap[mapY][mapX] != '.') {
        break;
      }
    }
    float distance = side == 0 ? sideX - deltaX : sideY - deltaY;
    if (distance < 0.05f) {
      distance = 0.05f;
    }
    doomZBuffer[column] = distance;

    int lineHeight = (int)(screenHeight / distance);
    int top = horizon - lineHeight / 2;
    int bottom = horizon + lineHeight / 2;
    int level = distance < 2.0f ? 0 : (distance < 4.0f ? 1 : (distance < 6.5f ? 2 : 3));
    if (side == 1 && level < 3) {
      level++;
    }
    int startY = max(top, 0);
    int endY = min(bottom, screenHeight - 1);
    for (int y = startY; y <= endY; y++) {
      if (y == top || y == bottom || doomShade(level, column, y)) {
        buffer[(y >> 3) * screenWidth + column] |= (1 << (y & 7));
      }
    }
    for (int y = max(endY + 1, horizon); y < screenHeight; y++) {
      int spacing = 2 + (screenHeight - 1 - y) / 7;
      if ((y & 1) == 0 && ((column + (y >> 1)) % spacing) == 0) {
        buffer[(y >> 3) * screenWidth + column] |= (1 << (y & 7));
      }
    }
  }
}

void doomRenderSprites(uint8_t* buffer, int horizon) {
  float directionX = cos(doomPlayerAngle);
  float directionY = sin(doomPlayerAngle);
  float planeX = -directionY * 0.66f;
  float planeY = directionX * 0.66f;
  float inverseDeterminant = 1.0f / (planeX * directionY - directionX * planeY);
  int spriteCount = 0;

  for (int index = 0; index < doomMaxSprites; index++) {
    float x = 0;
    float y = 0;
    int kind = -1;
    if (index < doomEnemyCount) {
      x = doomEnemies[index].x;
      y = doomEnemies[index].y;
      kind = doomEnemies[index].alive ? doomKindEnemy : doomKindCorpse;
    } else if (index >= doomMaxEnemies && index < doomMaxEnemies + doomPickupCount) {
      DoomPickup &pickup = doomPickups[index - doomMaxEnemies];
      if (pickup.active) {
        x = pickup.x;
        y = pickup.y;
        kind = pickup.kind;
      }
    } else if (index >= doomMaxEnemies + doomPickupCount) {
      DoomFireball &fireball = doomFireballs[index - doomMaxEnemies - doomPickupCount];
      if (fireball.active) {
        x = fireball.x;
        y = fireball.y;
        kind = doomKindFireball;
      }
    }
    if (kind < 0) {
      continue;
    }
    float relativeX = x - doomPlayerX;
    float relativeY = y - doomPlayerY;
    float transformX = inverseDeterminant * (directionY * relativeX - directionX * relativeY);
    float transformY = inverseDeterminant * (-planeY * relativeX + planeX * relativeY);
    if (transformY < 0.2f) {
      continue;
    }
    DoomSprite &sprite = doomSprites[spriteCount++];
    sprite.kind = kind;
    sprite.depth = transformY;
    sprite.screenX = (int)((screenWidth / 2) * (1.0f + transformX / transformY));
  }

  for (int first = 1; first < spriteCount; first++) {
    DoomSprite current = doomSprites[first];
    int second = first - 1;
    while (second >= 0 && doomSprites[second].depth < current.depth) {
      doomSprites[second + 1] = doomSprites[second];
      second--;
    }
    doomSprites[second + 1] = current;
  }
  for (int index = 0; index < spriteCount; index++) {
    doomDrawSprite(buffer, doomSprites[index], horizon);
  }
}

void doomDrawWeapon(unsigned long now) {
  int sway = (int)(doomBobOffset * 2.0f);
  int recoil = now < doomMuzzleUntil ? 3 : 0;
  int baseX = 64 + sway;
  display.setDrawColor(0);
  display.drawBox(baseX - 6, 46 + recoil, 13, 18);
  display.setDrawColor(1);
  display.drawBox(baseX - 1, 44 + recoil, 3, 6);
  display.drawBox(baseX - 4, 50 + recoil, 9, 6);
  display.drawBox(baseX - 3, 56 + recoil, 7, 8);
  display.setDrawColor(0);
  display.drawVLine(baseX, 52 + recoil, 3);
  display.setDrawColor(1);
  if (now < doomMuzzleUntil) {
    display.drawDisc(baseX, 40, 3);
    display.drawLine(baseX, 34, baseX, 43);
    display.drawLine(baseX - 5, 37, baseX + 5, 43);
    display.drawLine(baseX + 5, 37, baseX - 5, 43);
  }
}

void doomDrawHud(unsigned long now) {
  char text[20];
  display.setDrawColor(2);
  display.drawPixel(64, 28);
  display.drawPixel(64, 36);
  display.drawPixel(60, 32);
  display.drawPixel(68, 32);
  display.setDrawColor(1);

  display.setFont(u8g2_font_5x7_tr);
  snprintf(text, sizeof(text), "HP %d", doomHealth);
  display.setDrawColor(0);
  display.drawBox(0, 56, display.getStrWidth(text) + 3, 8);
  display.setDrawColor(1);
  display.drawStr(1, 63, text);

  snprintf(text, sizeof(text), "AM %d", doomAmmo);
  int ammoWidth = display.getStrWidth(text);
  display.setDrawColor(0);
  display.drawBox(screenWidth - ammoWidth - 3, 56, ammoWidth + 3, 8);
  display.setDrawColor(1);
  display.drawStr(screenWidth - ammoWidth - 1, 63, text);

  snprintf(text, sizeof(text), "K%d L%d", doomKills, doomLevel);
  drawScore(text);

  if (now < doomBannerUntil) {
    snprintf(text, sizeof(text), "LEVEL %d", doomLevel);
    display.setFont(u8g2_font_ncenB10_tr);
    int width = display.getStrWidth(text);
    display.setDrawColor(0);
    display.drawBox(64 - width / 2 - 4, 12, width + 8, 16);
    display.setDrawColor(1);
    display.drawFrame(64 - width / 2 - 4, 12, width + 8, 16);
    drawCentered(25, text);
  }
  if (now < doomDamageUntil && (now / 50) % 2 == 0) {
    display.setDrawColor(2);
    display.drawBox(0, 0, screenWidth, screenHeight);
    display.setDrawColor(1);
  }
}

void doomUpdate() {
  if (doomOver) {
    drawGameOver("DOOM", doomKills, doomBest);
    if (buttonPressedEvent) {
      doomInit();
    }
    return;
  }

  unsigned long now = millis();
  float deltaTime = constrain((now - doomLastTime) / 1000.0f, 0.0f, 0.08f);
  doomLastTime = now;

  float forward = abs(stickY) > joystickDeadZone ? -stickY / 1900.0f : 0.0f;
  float turn = abs(stickX) > joystickDeadZone ? stickX / 1900.0f : 0.0f;
  forward = constrain(forward, -1.0f, 1.0f);
  turn = constrain(turn, -1.0f, 1.0f);
  doomPlayerAngle += turn * 2.4f * deltaTime;
  float moveDistance = forward * 2.4f * deltaTime;
  float newX = doomPlayerX + cos(doomPlayerAngle) * moveDistance;
  float newY = doomPlayerY + sin(doomPlayerAngle) * moveDistance;
  if (doomCanStand(newX, doomPlayerY, 0.22f)) {
    doomPlayerX = newX;
  }
  if (doomCanStand(doomPlayerX, newY, 0.22f)) {
    doomPlayerY = newY;
  }
  bool moving = fabs(forward) > 0.1f;
  if (moving) {
    doomBobPhase += deltaTime * 9.0f;
  }
  float bobTarget = moving ? sin(doomBobPhase) * 1.5f : 0.0f;
  doomBobOffset += (bobTarget - doomBobOffset) * 0.3f;

  if (buttonPressedEvent) {
    doomFire(now);
  }

  int aliveCount = 0;
  for (int index = 0; index < doomEnemyCount; index++) {
    DoomEnemy &enemy = doomEnemies[index];
    if (!enemy.alive) {
      continue;
    }
    aliveCount++;
    float deltaX = doomPlayerX - enemy.x;
    float deltaY = doomPlayerY - enemy.y;
    float distance = sqrt(deltaX * deltaX + deltaY * deltaY);
    if (distance < 0.01f) {
      continue;
    }
    bool sees = doomLineOfSight(enemy.x, enemy.y, doomPlayerX, doomPlayerY);
    if (!enemy.awake && sees && distance < 8.0f) {
      enemy.awake = true;
    }
    if (!enemy.awake) {
      continue;
    }
    if (distance > 2.2f || !sees) {
      float moveX = deltaX / distance * 0.9f * deltaTime;
      float moveY = deltaY / distance * 0.9f * deltaTime;
      if (doomCanStand(enemy.x + moveX, enemy.y, 0.25f)) {
        enemy.x += moveX;
      }
      if (doomCanStand(enemy.x, enemy.y + moveY, 0.25f)) {
        enemy.y += moveY;
      }
    }
    if (sees && now >= enemy.nextAttackTime) {
      if (distance < 1.2f) {
        doomHurt(8);
      } else if (distance < 7.0f) {
        doomSpawnFireball(enemy.x, enemy.y);
      }
      enemy.nextAttackTime = now + random(1400, 2400);
    }
  }

  for (int index = 0; index < doomMaxFireballs; index++) {
    DoomFireball &fireball = doomFireballs[index];
    if (!fireball.active) {
      continue;
    }
    fireball.x += fireball.velocityX * deltaTime;
    fireball.y += fireball.velocityY * deltaTime;
    if (doomIsWall(fireball.x, fireball.y)) {
      fireball.active = false;
      continue;
    }
    float deltaX = doomPlayerX - fireball.x;
    float deltaY = doomPlayerY - fireball.y;
    if (deltaX * deltaX + deltaY * deltaY < 0.16f) {
      fireball.active = false;
      doomHurt(10);
    }
  }
  if (doomOver) {
    return;
  }

  for (int index = 0; index < doomPickupCount; index++) {
    DoomPickup &pickup = doomPickups[index];
    if (!pickup.active) {
      continue;
    }
    float deltaX = doomPlayerX - pickup.x;
    float deltaY = doomPlayerY - pickup.y;
    if (deltaX * deltaX + deltaY * deltaY < 0.3f) {
      if (pickup.kind == doomKindHealth && doomHealth < 100) {
        doomHealth = min(100, doomHealth + 40);
        pickup.active = false;
        beep(1200, 25);
      } else if (pickup.kind == doomKindAmmo) {
        doomAmmo += 15;
        pickup.active = false;
        beep(1000, 25);
      }
    }
  }

  if (aliveCount == 0) {
    doomLevel++;
    doomHealth = min(100, doomHealth + 20);
    doomAmmo += 20;
    for (int index = 0; index < doomMaxFireballs; index++) {
      doomFireballs[index].active = false;
    }
    doomResetPickups();
    doomSpawnEnemies();
    doomBannerUntil = now + 1500;
    beep(800, 60);
    beep(1100, 60);
    beep(1500, 100);
  }

  int horizon = screenHeight / 2 + (int)doomBobOffset;
  display.clearBuffer();
  uint8_t* buffer = display.getBufferPtr();
  doomRenderWorld(buffer, horizon);
  doomRenderSprites(buffer, horizon);
  doomDrawWeapon(now);
  doomDrawHud(now);
  display.sendBuffer();
}

const int runnerHorizon = 20;
const int runnerGround = 58;
const int runnerLaneWidth = 26;
const int runnerMaxObstacles = 10;
const int runnerMaxCoins = 14;
const int runnerMaxDrawables = runnerMaxObstacles + runnerMaxCoins;
const float runnerSpawnZ = 18.0f;
const float runnerDepthFactor = 0.35f;
const float runnerCornerLength = 4.0f;

enum runnerObstacleKind { runnerKindLow, runnerKindOverhead, runnerKindBlock };

struct RunnerObstacle {
  float z;
  int lane;
  int kind;
  float length;
  bool wide;
  bool hit;
  bool active;
};

struct RunnerCoin {
  float z;
  int lane;
  int lift;
  bool active;
};

RunnerObstacle runnerObstacles[runnerMaxObstacles];
RunnerCoin runnerCoins[runnerMaxCoins];
float runnerDrawZ[runnerMaxDrawables];
int runnerDrawType[runnerMaxDrawables];
int runnerDrawIndex[runnerMaxDrawables];
int runnerMode = 0;
float runnerPlayerLane = 0;
int runnerTargetLane = 0;
float runnerJumpHeight = 0;
float runnerJumpVelocity = 0;
unsigned long runnerSlideUntil = 0;
float runnerDistance = 0;
float runnerNextRow = 0;
float runnerStripeOffset = 0;
float runnerCurve = 0;
int runnerCoinTotal = 0;
int runnerBest[2] = {0, 0};
bool runnerOver = false;
unsigned long runnerLastTime = 0;
unsigned long runnerStumbleUntil = 0;
unsigned long runnerGuardUntil = 0;
int runnerRunFrame = 0;
bool runnerCornerActive = false;
float runnerCornerZ = 0;
int runnerCornerDirection = 1;
float runnerSinceCorner = 0;
int runnerSwingFrames = 0;
int runnerSwingDirection = 1;

float runnerScale(float z) {
  return 1.0f / (1.0f + z * runnerDepthFactor);
}

int runnerScreenY(float scale) {
  return runnerHorizon + (int)((runnerGround - runnerHorizon) * scale);
}

int runnerScreenX(float lane, float scale) {
  return 64 + (int)(runnerCurve * (1.0f - scale) + lane * runnerLaneWidth * scale);
}

int runnerScore() {
  return (int)(runnerDistance / 4.0f) + runnerCoinTotal * 10;
}

void runnerHit(unsigned long now) {
  if (now < runnerStumbleUntil) {
    return;
  }
  if (now < runnerGuardUntil) {
    runnerOver = true;
    if (runnerScore() > runnerBest[runnerMode]) {
      runnerBest[runnerMode] = runnerScore();
    }
    playGameOverTone();
  } else {
    runnerStumbleUntil = now + 800;
    runnerGuardUntil = now + 5000;
    flashLed(150);
    beep(160, 40);
  }
}

void runnerAddObstacle(int lane, int kind, float length, bool wide) {
  for (int index = 0; index < runnerMaxObstacles; index++) {
    if (!runnerObstacles[index].active) {
      runnerObstacles[index].z = runnerSpawnZ;
      runnerObstacles[index].lane = lane;
      runnerObstacles[index].kind = kind;
      runnerObstacles[index].length = length;
      runnerObstacles[index].wide = wide;
      runnerObstacles[index].hit = false;
      runnerObstacles[index].active = true;
      return;
    }
  }
}

void runnerAddCoins(int lane, int count, int lift) {
  int placed = 0;
  for (int index = 0; index < runnerMaxCoins && placed < count; index++) {
    if (!runnerCoins[index].active) {
      runnerCoins[index].z = runnerSpawnZ + placed * 1.1f;
      runnerCoins[index].lane = lane;
      runnerCoins[index].lift = lift;
      runnerCoins[index].active = true;
      placed++;
    }
  }
}

void runnerAddCoinArc(int lane) {
  const int lifts[5] = {0, 9, 14, 9, 0};
  int placed = 0;
  for (int index = 0; index < runnerMaxCoins && placed < 5; index++) {
    if (!runnerCoins[index].active) {
      runnerCoins[index].z = runnerSpawnZ + placed * 0.9f;
      runnerCoins[index].lane = lane;
      runnerCoins[index].lift = lifts[placed];
      runnerCoins[index].active = true;
      placed++;
    }
  }
}

void runnerSpawnRow() {
  if (runnerMode == 1 && runnerSinceCorner > 120.0f) {
    runnerCornerActive = true;
    runnerCornerZ = runnerSpawnZ;
    runnerCornerDirection = random(2) ? 1 : -1;
    runnerNextRow = runnerDistance + 100000.0f;
    return;
  }

  int lane = random(3) - 1;
  int other = ((lane + 2) % 3) - 1;
  int third = ((lane + 3) % 3) - 1;
  float extra = 0;
  int pattern = random(7);

  if (runnerMode == 0) {
    if (pattern == 0) {
      runnerAddObstacle(lane, runnerKindLow, 0.4f, false);
      runnerAddCoins(other, 4, 0);
    } else if (pattern == 1) {
      runnerAddObstacle(lane, runnerKindOverhead, 0.4f, false);
      runnerAddCoins(other, 4, 0);
    } else if (pattern == 2) {
      runnerAddObstacle(lane, runnerKindBlock, 3.0f, false);
      runnerAddCoins(third, 4, 0);
      extra = 3.0f;
    } else if (pattern == 3) {
      runnerAddObstacle(lane, runnerKindLow, 0.4f, false);
      runnerAddObstacle(other, runnerKindLow, 0.4f, false);
      runnerAddCoins(third, 3, 0);
    } else if (pattern == 4) {
      runnerAddObstacle(lane, runnerKindBlock, 3.0f, false);
      runnerAddObstacle(other, runnerKindBlock, 3.0f, false);
      runnerAddCoins(third, 5, 0);
      extra = 3.0f;
    } else if (pattern == 5) {
      runnerAddCoins(lane, 6, 0);
    } else {
      runnerAddObstacle(lane, runnerKindLow, 0.4f, false);
      runnerAddObstacle(other, runnerKindOverhead, 0.4f, false);
      runnerAddCoins(third, 3, 0);
    }
  } else {
    if (pattern == 0) {
      runnerAddObstacle(lane, runnerKindLow, 0.4f, false);
      runnerAddCoins(other, 4, 0);
    } else if (pattern == 1) {
      runnerAddObstacle(lane, runnerKindBlock, 1.8f, false);
      runnerAddCoins(other, 4, 0);
      extra = 1.8f;
    } else if (pattern == 2) {
      runnerAddObstacle(0, runnerKindOverhead, 0.4f, true);
    } else if (pattern == 3) {
      runnerAddObstacle(lane, runnerKindBlock, 1.8f, false);
      runnerAddObstacle(other, runnerKindBlock, 1.8f, false);
      runnerAddCoins(third, 4, 0);
      extra = 1.8f;
    } else if (pattern == 4) {
      runnerAddObstacle(lane, runnerKindLow, 0.4f, false);
      runnerAddObstacle(other, runnerKindLow, 0.4f, false);
    } else if (pattern == 5) {
      runnerAddCoinArc(lane);
    } else {
      runnerAddObstacle(0, runnerKindBlock, 1.6f, true);
      extra = 1.6f;
    }
  }
  runnerNextRow = runnerDistance + random(55, 85) / 10.0f + extra;
}

void runnerStart(int mode) {
  runnerMode = mode;
  runnerPlayerLane = 0;
  runnerTargetLane = 0;
  runnerJumpHeight = 0;
  runnerJumpVelocity = 0;
  runnerSlideUntil = 0;
  runnerDistance = 0;
  runnerNextRow = 6.0f;
  runnerStripeOffset = 0;
  runnerCurve = 0;
  runnerCoinTotal = 0;
  runnerOver = false;
  runnerLastTime = millis();
  runnerStumbleUntil = 0;
  runnerGuardUntil = 0;
  runnerRunFrame = 0;
  runnerCornerActive = false;
  runnerSinceCorner = 0;
  runnerSwingFrames = 0;
  for (int index = 0; index < runnerMaxObstacles; index++) {
    runnerObstacles[index].active = false;
  }
  for (int index = 0; index < runnerMaxCoins; index++) {
    runnerCoins[index].active = false;
  }
}

void runnerDrawRoadLine(float laneA, float zA, float laneB, float zB) {
  float scaleA = runnerScale(zA);
  float scaleB = runnerScale(zB);
  display.drawLine(runnerScreenX(laneA, scaleA), runnerScreenY(scaleA), runnerScreenX(laneB, scaleB), runnerScreenY(scaleB));
}

void runnerDrawBackground() {
  display.drawHLine(0, runnerHorizon, screenWidth);
  int offset = (int)(runnerCurve * 0.3f);
  if (runnerMode == 0) {
    for (int x = -8; x < screenWidth + 8; x += 8) {
      int height = 3 + ((x + 8) / 8 * 5) % 7;
      display.drawFrame(x + offset, runnerHorizon - height, 8, height);
    }
  } else {
    for (int x = -16; x < screenWidth + 16; x += 16) {
      int peak = 6 + ((x + 16) / 16 * 5) % 6;
      display.drawLine(x + offset, runnerHorizon, x + offset + 8, runnerHorizon - peak);
      display.drawLine(x + offset + 8, runnerHorizon - peak, x + offset + 16, runnerHorizon);
    }
  }
  display.drawCircle(108, 7, 4);
}

void runnerDrawRoad() {
  float leftEnd = 30.0f;
  float rightEnd = 30.0f;
  float limit = runnerSpawnZ;
  if (runnerCornerActive) {
    limit = runnerCornerZ;
    if (runnerCornerDirection < 0) {
      leftEnd = runnerCornerZ;
      rightEnd = runnerCornerZ + runnerCornerLength;
    } else {
      rightEnd = runnerCornerZ;
      leftEnd = runnerCornerZ + runnerCornerLength;
    }
  }
  runnerDrawRoadLine(-1.5f, leftEnd, -1.5f, -0.6f);
  runnerDrawRoadLine(1.5f, rightEnd, 1.5f, -0.6f);
  if (runnerMode == 1) {
    runnerDrawRoadLine(-1.68f, leftEnd, -1.68f, -0.6f);
    runnerDrawRoadLine(1.68f, rightEnd, 1.68f, -0.6f);
  }

  if (runnerCornerActive) {
    float nearScale = runnerScale(runnerCornerZ);
    float farScale = runnerScale(runnerCornerZ + runnerCornerLength);
    int nearY = runnerScreenY(nearScale);
    int farY = runnerScreenY(farScale);
    int farLeft = runnerScreenX(-1.5f, farScale);
    int farRight = runnerScreenX(1.5f, farScale);
    display.drawHLine(farLeft, farY, farRight - farLeft + 1);
    if (runnerCornerDirection < 0) {
      display.drawHLine(0, nearY, runnerScreenX(-1.5f, nearScale));
      display.drawHLine(0, farY, farLeft);
    } else {
      int nearRight = runnerScreenX(1.5f, nearScale);
      display.drawHLine(nearRight, nearY, screenWidth - nearRight);
      display.drawHLine(farRight, farY, screenWidth - farRight);
    }
  }

  float period = 2.4f;
  float offset = fmod(runnerStripeOffset, period);
  for (float z = -offset; z < 18.0f; z += period) {
    float zStart = max(z, -0.6f);
    float zEnd = z + 1.0f;
    if (zEnd <= -0.6f || z > limit) {
      continue;
    }
    runnerDrawRoadLine(-0.5f, zEnd, -0.5f, zStart);
    runnerDrawRoadLine(0.5f, zEnd, 0.5f, zStart);
  }

  if (runnerMode == 1) {
    float tilePeriod = 2.0f;
    float tileOffset = fmod(runnerStripeOffset, tilePeriod);
    for (float z = -tileOffset + tilePeriod; z < limit && z < 17.0f; z += tilePeriod) {
      float scale = runnerScale(z);
      int y = runnerScreenY(scale);
      int left = runnerScreenX(-1.5f, scale);
      int right = runnerScreenX(1.5f, scale);
      for (int x = left; x < right; x += 3) {
        display.drawPixel(x, y);
      }
    }
  }

  float postPeriod = 4.0f;
  float postOffset = fmod(runnerStripeOffset, postPeriod);
  for (float z = -postOffset + postPeriod; z < 16.0f && z < limit - 0.5f; z += postPeriod) {
    float scale = runnerScale(z);
    int y = runnerScreenY(scale);
    int height = (int)(14 * scale) + 1;
    for (int side = -1; side <= 1; side += 2) {
      int x = runnerScreenX(side * 2.05f, scale);
      display.drawVLine(x, y - height, height);
      if (runnerMode == 1) {
        display.drawBox(x - 1, y - height - 1, 3, 2);
      }
    }
  }
}

void runnerDrawBlock(float lane, float widthLanes, float z, float length, float lift, float height, int style) {
  float nearZ = max(z, -0.5f);
  float farZ = z + length;
  if (farZ < -0.5f) {
    return;
  }
  float nearScale = runnerScale(nearZ);
  float farScale = runnerScale(farZ);
  int nearX = runnerScreenX(lane, nearScale);
  int farX = runnerScreenX(lane, farScale);
  int nearHalf = (int)(widthLanes * runnerLaneWidth * nearScale / 2);
  int farHalf = (int)(widthLanes * runnerLaneWidth * farScale / 2);
  int nearBottom = runnerScreenY(nearScale) - (int)(lift * nearScale);
  int nearTop = nearBottom - (int)(height * nearScale);
  int farBottom = runnerScreenY(farScale) - (int)(lift * farScale);
  int farTop = farBottom - (int)(height * farScale);
  if (length > 0.5f) {
    display.drawLine(nearX - nearHalf, nearTop, farX - farHalf, farTop);
    display.drawLine(nearX + nearHalf, nearTop, farX + farHalf, farTop);
    display.drawHLine(farX - farHalf, farTop, farHalf * 2 + 1);
    display.drawVLine(farX - farHalf, farTop, farBottom - farTop + 1);
    display.drawVLine(farX + farHalf, farTop, farBottom - farTop + 1);
  }
  int left = nearX - nearHalf;
  int width = nearHalf * 2 + 1;
  int boxHeight = nearBottom - nearTop + 1;
  display.drawBox(left, nearTop, width, boxHeight);
  display.setDrawColor(0);
  if (style == 0 && width > 8 && boxHeight > 8) {
    display.drawBox(left + 2, nearTop + 2, max(1, width / 2 - 3), max(1, boxHeight / 3));
    display.drawBox(left + width / 2 + 1, nearTop + 2, max(1, width / 2 - 3), max(1, boxHeight / 3));
  } else if (style == 1 && width > 5) {
    for (int x = left; x < left + width; x += 4) {
      display.drawLine(x, nearBottom, x + 2, nearTop);
    }
  }
  display.setDrawColor(1);
}

void runnerDrawPit(float lane, float widthLanes, float z, float length) {
  float nearZ = max(z, -0.5f);
  float farZ = z + length;
  if (farZ < -0.5f) {
    return;
  }
  float nearScale = runnerScale(nearZ);
  float farScale = runnerScale(farZ);
  int nearY = runnerScreenY(nearScale);
  int farY = runnerScreenY(farScale);
  int nearHalf = (int)(widthLanes * runnerLaneWidth * nearScale / 2);
  int farHalf = (int)(widthLanes * runnerLaneWidth * farScale / 2);
  int nearX = runnerScreenX(lane, nearScale);
  int farX = runnerScreenX(lane, farScale);
  display.setDrawColor(0);
  for (int y = farY; y <= nearY; y++) {
    float fraction = nearY == farY ? 1.0f : (float)(y - farY) / (nearY - farY);
    int center = farX + (int)((nearX - farX) * fraction);
    int half = farHalf + (int)((nearHalf - farHalf) * fraction);
    display.drawHLine(center - half, y, half * 2 + 1);
  }
  display.setDrawColor(1);
  display.drawHLine(nearX - nearHalf, nearY, nearHalf * 2 + 1);
  display.drawHLine(nearX - nearHalf, nearY + 1, nearHalf * 2 + 1);
  display.drawHLine(farX - farHalf, farY, farHalf * 2 + 1);
  display.drawLine(nearX - nearHalf, nearY, farX - farHalf, farY);
  display.drawLine(nearX + nearHalf, nearY, farX + farHalf, farY);
  for (int y = farY + 2; y < nearY - 1; y += 3) {
    display.drawPixel(farX, y);
  }
}

void runnerDrawOverheadPosts(float lane, float halfLanes, float z) {
  float scale = runnerScale(max(z, -0.5f));
  int ground = runnerScreenY(scale);
  int barBottom = ground - (int)(12 * scale);
  for (int side = -1; side <= 1; side += 2) {
    int x = runnerScreenX(lane + side * halfLanes, scale);
    display.drawVLine(x, barBottom, ground - barBottom + 1);
  }
}

void runnerDrawObstacle(const RunnerObstacle &obstacle) {
  if (obstacle.kind == runnerKindLow) {
    runnerDrawBlock(obstacle.lane, 0.8f, obstacle.z, 0.0f, 0.0f, 8.0f, 1);
  } else if (obstacle.kind == runnerKindOverhead) {
    float halfLanes = obstacle.wide ? 1.45f : 0.45f;
    runnerDrawOverheadPosts(obstacle.lane, halfLanes, obstacle.z);
    runnerDrawBlock(obstacle.lane, halfLanes * 2.0f, obstacle.z, 0.0f, 12.0f, 5.0f, 2);
  } else if (runnerMode == 0) {
    runnerDrawBlock(obstacle.lane, 0.85f, obstacle.z, obstacle.length, 0.0f, 34.0f, 0);
  } else {
    runnerDrawPit(obstacle.lane, obstacle.wide ? 3.0f : 1.0f, obstacle.z, obstacle.length);
  }
}

void runnerDrawCoin(const RunnerCoin &coin, unsigned long now) {
  if (coin.z < -0.5f) {
    return;
  }
  float scale = runnerScale(coin.z);
  int x = runnerScreenX(coin.lane, scale);
  int y = runnerScreenY(scale) - (int)((coin.lift + 6) * scale);
  int radius = 1 + (int)(4 * scale);
  bool faceOn = ((int)(now / 120) + (int)(coin.z * 2.0f)) % 2 == 0;
  if (radius <= 1) {
    display.drawPixel(x, y);
  } else if (faceOn) {
    display.drawCircle(x, y, radius);
    display.drawPixel(x, y);
  } else {
    display.drawBox(x - 1, y - radius, 2, radius * 2 + 1);
  }
}

void runnerDrawPlayer(unsigned long now) {
  int x = runnerScreenX(runnerPlayerLane, 1.0f);
  int footY = runnerGround - (int)runnerJumpHeight;
  bool sliding = now < runnerSlideUntil;
  bool airborne = runnerJumpHeight > 0.5f;
  if (now < runnerStumbleUntil && (now / 60) % 2 == 0) {
    return;
  }
  int swing = ((runnerRunFrame / 3) % 2 == 0) ? 3 : -3;
  display.setDrawColor(0);
  display.drawBox(x - 8, footY - 22, 17, 23);
  display.setDrawColor(1);
  if (sliding) {
    display.drawDisc(x + 5, footY - 6, 3);
    display.drawLine(x - 8, footY - 3, x + 3, footY - 5);
    display.drawLine(x - 8, footY - 2, x + 3, footY - 4);
    display.drawLine(x + 1, footY - 5, x + 6, footY - 1);
    display.drawLine(x - 8, footY - 3, x - 11, footY - 1);
    return;
  }
  display.drawDisc(x, footY - 17, 3);
  display.drawLine(x, footY - 14, x, footY - 7);
  display.drawBox(x - 3, footY - 13, 2, 4);
  if (airborne) {
    display.drawLine(x, footY - 12, x - 5, footY - 15);
    display.drawLine(x, footY - 12, x + 5, footY - 15);
    display.drawLine(x, footY - 7, x - 4, footY - 4);
    display.drawLine(x - 4, footY - 4, x - 1, footY - 1);
    display.drawLine(x, footY - 7, x + 4, footY - 4);
    display.drawLine(x + 4, footY - 4, x + 1, footY - 1);
  } else {
    display.drawLine(x, footY - 12, x - 4, footY - 8 + swing);
    display.drawLine(x, footY - 12, x + 4, footY - 8 - swing);
    display.drawLine(x, footY - 7, x + swing, footY);
    display.drawLine(x, footY - 7, x - swing, footY);
  }
}

void runnerDrawChaser(unsigned long now) {
  if (now >= runnerGuardUntil) {
    return;
  }
  int x = 64 + (int)(sin(now / 120.0f) * 4);
  display.setDrawColor(0);
  display.drawDisc(x, 66, 13);
  display.setDrawColor(1);
  display.drawCircle(x, 66, 12);
  if (runnerMode == 0) {
    display.drawDisc(x, 60, 5);
    display.drawBox(x - 7, 54, 15, 2);
    display.drawBox(x - 4, 50, 9, 4);
  } else {
    display.drawDisc(x, 60, 6);
    display.setDrawColor(0);
    display.drawPixel(x - 3, 59);
    display.drawPixel(x + 3, 59);
    display.drawHLine(x - 3, 63, 7);
    display.setDrawColor(1);
  }
}

void runnerDrawHud() {
  char text[16];
  snprintf(text, sizeof(text), "%d", runnerScore());
  drawScore(text);
  snprintf(text, sizeof(text), "%d", runnerCoinTotal);
  display.setFont(u8g2_font_5x7_tr);
  int width = display.getStrWidth(text);
  display.setDrawColor(0);
  display.drawBox(0, 0, width + 12, 8);
  display.setDrawColor(1);
  display.drawCircle(4, 4, 3);
  display.drawStr(10, 7, text);
  if (runnerCornerActive && runnerCornerZ < 11.0f && (millis() / 200) % 2 == 0) {
    display.setDrawColor(0);
    display.drawBox(30, 10, 68, 9);
    display.setDrawColor(1);
    drawCentered(17, runnerCornerDirection < 0 ? "<< TURN LEFT" : "TURN RIGHT >>");
  }
}

void runnerRender(unsigned long now) {
  display.clearBuffer();
  runnerDrawBackground();
  runnerDrawRoad();

  int count = 0;
  for (int index = 0; index < runnerMaxObstacles; index++) {
    if (runnerObstacles[index].active) {
      runnerDrawZ[count] = runnerObstacles[index].z;
      runnerDrawType[count] = 0;
      runnerDrawIndex[count] = index;
      count++;
    }
  }
  for (int index = 0; index < runnerMaxCoins; index++) {
    if (runnerCoins[index].active) {
      runnerDrawZ[count] = runnerCoins[index].z;
      runnerDrawType[count] = 1;
      runnerDrawIndex[count] = index;
      count++;
    }
  }
  for (int first = 1; first < count; first++) {
    float z = runnerDrawZ[first];
    int type = runnerDrawType[first];
    int index = runnerDrawIndex[first];
    int second = first - 1;
    while (second >= 0 && runnerDrawZ[second] < z) {
      runnerDrawZ[second + 1] = runnerDrawZ[second];
      runnerDrawType[second + 1] = runnerDrawType[second];
      runnerDrawIndex[second + 1] = runnerDrawIndex[second];
      second--;
    }
    runnerDrawZ[second + 1] = z;
    runnerDrawType[second + 1] = type;
    runnerDrawIndex[second + 1] = index;
  }

  bool playerDrawn = false;
  for (int item = 0; item < count; item++) {
    if (!playerDrawn && runnerDrawZ[item] <= 0.2f) {
      runnerDrawPlayer(now);
      playerDrawn = true;
    }
    if (runnerDrawType[item] == 0) {
      runnerDrawObstacle(runnerObstacles[runnerDrawIndex[item]]);
    } else {
      runnerDrawCoin(runnerCoins[runnerDrawIndex[item]], now);
    }
  }
  if (!playerDrawn) {
    runnerDrawPlayer(now);
  }
  runnerDrawChaser(now);
  runnerDrawHud();
  display.sendBuffer();
}

void runnerUpdate() {
  const char* title = runnerMode == 0 ? "SUBWAY RUN" : "TEMPLE RUN";
  if (runnerOver) {
    drawGameOver(title, runnerScore(), runnerBest[runnerMode]);
    if (buttonPressedEvent) {
      runnerStart(runnerMode);
    }
    return;
  }

  unsigned long now = millis();
  float deltaTime = constrain((now - runnerLastTime) / 1000.0f, 0.0f, 0.06f);
  runnerLastTime = now;
  float speed = (runnerMode == 0 ? 5.5f : 5.0f) + min(runnerDistance / 300.0f, 5.5f);
  if (now < runnerStumbleUntil) {
    speed *= 0.6f;
  }
  float travel = speed * deltaTime;
  runnerDistance += travel;
  runnerStripeOffset += travel;
  runnerSinceCorner += travel;
  runnerRunFrame++;

  bool cornerWindow = runnerCornerActive && runnerCornerZ < 4.5f;
  if (stickEventX != 0) {
    if (cornerWindow) {
      if (stickEventX == runnerCornerDirection) {
        runnerCornerActive = false;
        runnerSinceCorner = 0;
        runnerSwingFrames = 16;
        runnerSwingDirection = stickEventX;
        runnerNextRow = runnerDistance + 5.0f;
        runnerCoinTotal += 2;
        beep(1400, 25);
      } else {
        runnerHit(now);
      }
    } else {
      runnerTargetLane = constrain(runnerTargetLane + stickEventX, -1, 1);
    }
  }
  bool jumpRequest = buttonPressedEvent || stickEventY < 0;
  bool grounded = runnerJumpHeight <= 0.1f && runnerJumpVelocity <= 0.0f;
  if (jumpRequest && grounded) {
    runnerJumpVelocity = 72.0f;
    beep(900, 6);
  }
  if (stickEventY > 0) {
    if (grounded) {
      runnerSlideUntil = now + 600;
    } else {
      runnerJumpVelocity = -160.0f;
    }
  }
  if (runnerJumpHeight > 0 || runnerJumpVelocity > 0) {
    runnerJumpHeight += runnerJumpVelocity * deltaTime;
    runnerJumpVelocity -= 230.0f * deltaTime;
    if (runnerJumpHeight <= 0) {
      runnerJumpHeight = 0;
      runnerJumpVelocity = 0;
    }
  }
  runnerPlayerLane += (runnerTargetLane - runnerPlayerLane) * 0.35f;

  float sway = runnerMode == 1 ? sin(runnerDistance * 0.05f) * 6.0f : 0.0f;
  float swing = 0;
  if (runnerSwingFrames > 0) {
    swing = -runnerSwingDirection * 44.0f * runnerSwingFrames / 16.0f;
    runnerSwingFrames--;
  }
  runnerCurve = sway + swing;

  bool sliding = now < runnerSlideUntil;
  for (int index = 0; index < runnerMaxObstacles; index++) {
    RunnerObstacle &obstacle = runnerObstacles[index];
    if (!obstacle.active) {
      continue;
    }
    obstacle.z -= travel;
    if (obstacle.z + obstacle.length < -1.0f) {
      obstacle.active = false;
      continue;
    }
    bool zOverlap = obstacle.z <= 0.3f && obstacle.z + obstacle.length >= -0.1f;
    bool laneOverlap = obstacle.wide || fabs(runnerPlayerLane - obstacle.lane) < 0.62f;
    if (obstacle.hit || !zOverlap || !laneOverlap) {
      continue;
    }
    bool collide = false;
    if (obstacle.kind == runnerKindLow) {
      collide = runnerJumpHeight < 8.0f;
    } else if (obstacle.kind == runnerKindOverhead) {
      collide = !sliding;
    } else if (runnerMode == 0) {
      collide = runnerJumpHeight < 36.0f;
    } else {
      collide = runnerJumpHeight < 3.0f;
    }
    if (collide) {
      obstacle.hit = true;
      runnerHit(now);
    }
  }
  for (int index = 0; index < runnerMaxCoins; index++) {
    RunnerCoin &coin = runnerCoins[index];
    if (!coin.active) {
      continue;
    }
    coin.z -= travel;
    if (coin.z < -1.0f) {
      coin.active = false;
      continue;
    }
    bool reachable = coin.lift <= 8 || runnerJumpHeight > 4.0f;
    if (coin.z > -0.45f && coin.z < 0.45f && fabs(runnerPlayerLane - coin.lane) < 0.62f && reachable) {
      coin.active = false;
      runnerCoinTotal++;
      beep(1800, 5);
    }
  }

  if (runnerCornerActive) {
    runnerCornerZ -= travel;
    if (runnerCornerZ < -0.3f) {
      runnerCornerActive = false;
      runnerSinceCorner = 0;
      runnerNextRow = runnerDistance + 6.0f;
      runnerHit(now);
    }
  } else if (runnerDistance >= runnerNextRow) {
    runnerSpawnRow();
  }

  if (runnerOver) {
    return;
  }
  runnerRender(now);
}

void subwayInit() {
  runnerStart(0);
}

void subwayUpdate() {
  runnerUpdate();
}

void templeInit() {
  runnerStart(1);
}

void templeUpdate() {
  runnerUpdate();
}

const int tetrisColumns = 10;
const int tetrisRows = 20;
const int tetrisCell = 3;
const int tetrisLeft = 49;
const int tetrisTop = 2;
const int8_t tetrisShapes[7][4][2] = {
  {{-1, 0}, {0, 0}, {1, 0}, {2, 0}},
  {{0, 0}, {1, 0}, {0, 1}, {1, 1}},
  {{-1, 0}, {0, 0}, {1, 0}, {0, 1}},
  {{0, 0}, {1, 0}, {-1, 1}, {0, 1}},
  {{-1, 0}, {0, 0}, {0, 1}, {1, 1}},
  {{-1, 0}, {0, 0}, {1, 0}, {-1, 1}},
  {{-1, 0}, {0, 0}, {1, 0}, {1, 1}}
};
const int tetrisLineScores[5] = {0, 40, 100, 300, 1200};

bool tetrisBoard[tetrisRows][tetrisColumns];
int tetrisPiece = 0;
int tetrisRotation = 0;
int tetrisPieceX = 4;
int tetrisPieceY = 0;
int tetrisNextPiece = 0;
int tetrisScore = 0;
int tetrisLines = 0;
int tetrisLevel = 0;
int tetrisBest = 0;
bool tetrisOver = false;
unsigned long tetrisLastDrop = 0;

void tetrisCellOffset(int piece, int rotation, int index, int &offsetX, int &offsetY) {
  int x = tetrisShapes[piece][index][0];
  int y = tetrisShapes[piece][index][1];
  int turns = (piece == 1) ? 0 : rotation;
  for (int turn = 0; turn < turns; turn++) {
    int newX = -y;
    int newY = x;
    x = newX;
    y = newY;
  }
  offsetX = x;
  offsetY = y;
}

bool tetrisFits(int piece, int rotation, int pieceX, int pieceY) {
  for (int index = 0; index < 4; index++) {
    int offsetX;
    int offsetY;
    tetrisCellOffset(piece, rotation, index, offsetX, offsetY);
    int cellX = pieceX + offsetX;
    int cellY = pieceY + offsetY;
    if (cellX < 0 || cellX >= tetrisColumns || cellY >= tetrisRows) {
      return false;
    }
    if (cellY >= 0 && tetrisBoard[cellY][cellX]) {
      return false;
    }
  }
  return true;
}

void tetrisSpawn() {
  tetrisPiece = tetrisNextPiece;
  tetrisNextPiece = random(7);
  tetrisRotation = 0;
  tetrisPieceX = 4;
  tetrisPieceY = 0;
  if (!tetrisFits(tetrisPiece, tetrisRotation, tetrisPieceX, tetrisPieceY)) {
    tetrisOver = true;
    if (tetrisScore > tetrisBest) {
      tetrisBest = tetrisScore;
    }
    playGameOverTone();
  }
}

void tetrisInit() {
  memset(tetrisBoard, 0, sizeof(tetrisBoard));
  tetrisScore = 0;
  tetrisLines = 0;
  tetrisLevel = 0;
  tetrisOver = false;
  tetrisNextPiece = random(7);
  tetrisLastDrop = millis();
  tetrisSpawn();
}

void tetrisLock() {
  for (int index = 0; index < 4; index++) {
    int offsetX;
    int offsetY;
    tetrisCellOffset(tetrisPiece, tetrisRotation, index, offsetX, offsetY);
    int cellX = tetrisPieceX + offsetX;
    int cellY = tetrisPieceY + offsetY;
    if (cellY >= 0) {
      tetrisBoard[cellY][cellX] = true;
    }
  }
  int cleared = 0;
  for (int row = tetrisRows - 1; row >= 0; row--) {
    bool full = true;
    for (int column = 0; column < tetrisColumns; column++) {
      if (!tetrisBoard[row][column]) {
        full = false;
        break;
      }
    }
    if (full) {
      for (int above = row; above > 0; above--) {
        for (int column = 0; column < tetrisColumns; column++) {
          tetrisBoard[above][column] = tetrisBoard[above - 1][column];
        }
      }
      for (int column = 0; column < tetrisColumns; column++) {
        tetrisBoard[0][column] = false;
      }
      cleared++;
      row++;
    }
  }
  if (cleared > 0) {
    tetrisScore += tetrisLineScores[cleared] * (tetrisLevel + 1);
    tetrisLines += cleared;
    tetrisLevel = tetrisLines / 10;
    flashLed(120);
    beep(900 + cleared * 250, 45);
  } else {
    beep(300, 12);
  }
  tetrisSpawn();
}

void tetrisDrawPiece(int piece, int rotation, int originX, int originY, int cell, bool filled) {
  for (int index = 0; index < 4; index++) {
    int offsetX;
    int offsetY;
    tetrisCellOffset(piece, rotation, index, offsetX, offsetY);
    int x = originX + offsetX * cell;
    int y = originY + offsetY * cell;
    if (filled) {
      display.drawBox(x, y, cell, cell);
    } else {
      display.drawFrame(x, y, cell, cell);
    }
  }
}

void tetrisUpdate() {
  if (tetrisOver) {
    drawGameOver("TETRIS", tetrisScore, tetrisBest);
    if (buttonPressedEvent) {
      tetrisInit();
    }
    return;
  }

  unsigned long now = millis();
  if (stickEventX != 0 && tetrisFits(tetrisPiece, tetrisRotation, tetrisPieceX + stickEventX, tetrisPieceY)) {
    tetrisPieceX += stickEventX;
  }
  if (buttonPressedEvent) {
    int newRotation = (tetrisRotation + 1) % 4;
    const int kicks[5] = {0, -1, 1, -2, 2};
    for (int attempt = 0; attempt < 5; attempt++) {
      if (tetrisFits(tetrisPiece, newRotation, tetrisPieceX + kicks[attempt], tetrisPieceY)) {
        tetrisRotation = newRotation;
        tetrisPieceX += kicks[attempt];
        beep(1200, 5);
        break;
      }
    }
  }
  if (stickEventY < 0) {
    while (tetrisFits(tetrisPiece, tetrisRotation, tetrisPieceX, tetrisPieceY + 1)) {
      tetrisPieceY++;
    }
    tetrisLock();
    tetrisLastDrop = now;
  }
  int interval = stickDown() ? 45 : max(80, 600 - tetrisLevel * 55);
  if (!tetrisOver && now - tetrisLastDrop >= (unsigned long)interval) {
    tetrisLastDrop = now;
    if (tetrisFits(tetrisPiece, tetrisRotation, tetrisPieceX, tetrisPieceY + 1)) {
      tetrisPieceY++;
    } else {
      tetrisLock();
    }
  }

  display.clearBuffer();
  display.drawFrame(tetrisLeft - 2, 0, tetrisColumns * tetrisCell + 4, tetrisRows * tetrisCell + 4);
  for (int row = 0; row < tetrisRows; row++) {
    for (int column = 0; column < tetrisColumns; column++) {
      if (tetrisBoard[row][column]) {
        display.drawFrame(tetrisLeft + column * tetrisCell, tetrisTop + row * tetrisCell, tetrisCell, tetrisCell);
      }
    }
  }
  if (!tetrisOver) {
    int ghostY = tetrisPieceY;
    while (tetrisFits(tetrisPiece, tetrisRotation, tetrisPieceX, ghostY + 1)) {
      ghostY++;
    }
    for (int index = 0; index < 4; index++) {
      int offsetX;
      int offsetY;
      tetrisCellOffset(tetrisPiece, tetrisRotation, index, offsetX, offsetY);
      display.drawPixel(tetrisLeft + (tetrisPieceX + offsetX) * tetrisCell + 1, tetrisTop + (ghostY + offsetY) * tetrisCell + 1);
    }
    tetrisDrawPiece(tetrisPiece, tetrisRotation, tetrisLeft + tetrisPieceX * tetrisCell, tetrisTop + tetrisPieceY * tetrisCell, tetrisCell, true);
  }

  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(2, 8, "SCORE");
  drawText(2, 17, "%d", tetrisScore);
  display.drawStr(2, 31, "LINES");
  drawText(2, 40, "%d", tetrisLines);
  display.drawStr(2, 54, "LEVEL");
  drawText(2, 63, "%d", tetrisLevel + 1);
  display.drawStr(92, 8, "NEXT");
  display.drawFrame(90, 11, 36, 24);
  tetrisDrawPiece(tetrisNextPiece, 0, 104, 20, 4, true);
  display.drawStr(92, 54, "BEST");
  drawText(92, 63, "%d", tetrisBest);
  display.sendBuffer();
}

struct MusicNote {
  uint16_t frequency;
  uint16_t durationMs;
  uint8_t flags;
};

const uint8_t musicFlagLed = 1;
const uint8_t musicFlagBeat = 2;

const MusicNote* volatile musicNotes = nullptr;
volatile int musicNoteCount = 0;
volatile int musicNoteIndex = 0;
volatile bool musicRunning = false;
volatile bool musicLoop = false;
volatile bool musicFinished = false;
volatile bool musicIdle = true;
volatile unsigned long musicBeatCount = 0;
TaskHandle_t musicTaskHandle = nullptr;

void musicTaskFunction(void* parameter) {
  unsigned long nextTime = 0;
  bool toneOn = false;
  for (;;) {
    if (!musicRunning || musicNotes == nullptr) {
      if (toneOn) {
        noTone(speakerPin);
        toneOn = false;
      }
      musicIdle = true;
      nextTime = 0;
      delay(5);
      continue;
    }
    musicIdle = false;
    if (musicNoteIndex >= musicNoteCount) {
      if (musicLoop) {
        musicNoteIndex = 0;
      } else {
        musicRunning = false;
        musicFinished = true;
        continue;
      }
    }
    MusicNote note = musicNotes[musicNoteIndex];
    musicNoteIndex = musicNoteIndex + 1;
    unsigned long now = millis();
    if (nextTime == 0 || nextTime + 200 < now) {
      nextTime = now;
    }
    if (note.frequency > 0 && soundEnabled) {
      tone(speakerPin, note.frequency);
      toneOn = true;
    } else if (toneOn) {
      noTone(speakerPin);
      toneOn = false;
    }
    digitalWrite(ledPin, (note.flags & musicFlagLed) ? HIGH : LOW);
    if (note.flags & musicFlagBeat) {
      musicBeatCount = musicBeatCount + 1;
    }
    nextTime += note.durationMs;
    while (millis() < nextTime && musicRunning) {
      delay(1);
    }
  }
}

void musicStart(const MusicNote* notes, int count, bool loopPlayback) {
  musicRunning = false;
  unsigned long waitStart = millis();
  while (!musicIdle && millis() - waitStart < 100) {
    delay(1);
  }
  musicNotes = notes;
  musicNoteCount = count;
  musicNoteIndex = 0;
  musicLoop = loopPlayback;
  musicFinished = false;
  musicBeatCount = 0;
  musicIdle = false;
  musicRunning = true;
}

void musicStop() {
  musicRunning = false;
  unsigned long waitStart = millis();
  while (!musicIdle && millis() - waitStart < 100) {
    delay(1);
  }
  digitalWrite(ledPin, LOW);
}

const int discoBars = 8;
const int discoStepsPerBar = 16;
const int discoStepMs = 125;
const int discoNoteCount = discoBars * discoStepsPerBar * 2;
const uint8_t discoBassRoots[4] = {45, 41, 48, 43};
const uint8_t discoLead[4][discoStepsPerBar] = {
  {69, 0, 72, 0, 76, 0, 72, 0, 69, 0, 72, 76, 79, 0, 76, 0},
  {65, 0, 69, 0, 72, 0, 69, 0, 65, 0, 69, 72, 77, 0, 72, 0},
  {67, 0, 72, 0, 76, 0, 72, 0, 67, 0, 72, 76, 79, 0, 76, 0},
  {67, 0, 71, 0, 74, 0, 71, 0, 67, 0, 71, 74, 79, 0, 74, 71}
};
MusicNote discoNotes[discoNoteCount];
unsigned long discoLastBeatCount = 0;
unsigned long discoBeatTime = 0;
bool discoPaused = false;

uint16_t midiToFrequency(int midiNote) {
  return (uint16_t)(440.0f * pow(2.0f, (midiNote - 69) / 12.0f));
}

void discoBuildMusic() {
  int index = 0;
  const int soundMs = discoStepMs * 8 / 10;
  for (int bar = 0; bar < discoBars; bar++) {
    int chord = bar % 4;
    for (int step = 0; step < discoStepsPerBar; step++) {
      int lead = discoLead[chord][step];
      int midiNote;
      if (lead != 0) {
        midiNote = lead + (bar >= 4 ? 12 : 0);
      } else {
        midiNote = discoBassRoots[chord] + (((step / 2) % 2 == 0) ? 0 : 12);
      }
      uint8_t flags = 0;
      if (step % 2 == 0) {
        flags |= musicFlagLed;
      }
      if (step % 4 == 0) {
        flags |= musicFlagBeat;
      }
      discoNotes[index].frequency = midiToFrequency(midiNote);
      discoNotes[index].durationMs = soundMs;
      discoNotes[index].flags = flags;
      index++;
      discoNotes[index].frequency = 0;
      discoNotes[index].durationMs = discoStepMs - soundMs;
      discoNotes[index].flags = flags;
      index++;
    }
  }
}

void discoInit() {
  discoBuildMusic();
  discoPaused = false;
  discoLastBeatCount = 0;
  discoBeatTime = millis();
  musicStart(discoNotes, discoNoteCount, true);
}

void discoDrawBall(int centerX, int centerY, int radius, float rotation) {
  display.drawVLine(centerX, 0, centerY - radius);
  display.drawCircle(centerX, centerY, radius);
  for (int line = -2; line <= 2; line++) {
    int offset = line * radius / 3;
    int half = (int)sqrt((float)(radius * radius - offset * offset));
    display.drawHLine(centerX - half, centerY + offset, half * 2 + 1);
  }
  for (int meridian = 0; meridian < 6; meridian++) {
    float angle = rotation + meridian * PI / 6.0f;
    int offset = (int)(sin(angle) * radius);
    int half = (int)sqrt((float)(radius * radius - offset * offset));
    display.drawVLine(centerX + offset, centerY - half, half * 2 + 1);
  }
}

void discoUpdate() {
  unsigned long now = millis();
  if (buttonPressedEvent) {
    discoPaused = !discoPaused;
    if (discoPaused) {
      musicStop();
    } else {
      musicStart(discoNotes, discoNoteCount, true);
    }
  }
  unsigned long beatCount = musicBeatCount;
  if (beatCount != discoLastBeatCount) {
    discoLastBeatCount = beatCount;
    discoBeatTime = now;
  }
  float pulse = 1.0f - constrain((now - discoBeatTime) / 300.0f, 0.0f, 1.0f);
  float rotation = now / 600.0f;

  display.clearBuffer();
  int radius = 11 + (int)(pulse * 2);
  for (int ray = 0; ray < 7; ray++) {
    float angle = rotation * 0.7f + ray * TWO_PI / 7.0f;
    for (int segment = 14; segment < 80; segment += 6) {
      int x0 = 64 + (int)(cos(angle) * segment);
      int y0 = 24 + (int)(sin(angle) * segment * 0.8f);
      int x1 = 64 + (int)(cos(angle) * (segment + 3));
      int y1 = 24 + (int)(sin(angle) * (segment + 3) * 0.8f);
      display.drawLine(x0, y0, x1, y1);
    }
  }
  display.setDrawColor(0);
  display.drawDisc(64, 24, radius + 2);
  display.setDrawColor(1);
  discoDrawBall(64, 24, radius, rotation);

  for (int sparkle = 0; sparkle < 5; sparkle++) {
    int x = 36 + (int)((beatCount * 37 + sparkle * 53) % 56);
    int y = 4 + (int)((beatCount * 29 + sparkle * 41) % 38);
    if (abs(x - 64) > radius + 2 || abs(y - 24) > radius + 2) {
      display.drawHLine(x - 2, y, 5);
      display.drawVLine(x, y - 2, 5);
    }
  }

  for (int side = 0; side < 2; side++) {
    for (int bar = 0; bar < 6; bar++) {
      int height = discoPaused ? 2 : 4 + (int)((sin(now / 110.0f + bar * 1.3f + side * 2.0f) + 1.0f) * (6.0f + pulse * 8.0f));
      int x = side == 0 ? 3 + bar * 5 : 95 + bar * 5;
      display.drawBox(x, 46 - height, 4, height);
    }
  }

  for (int column = 0; column < 8; column++) {
    for (int row = 0; row < 2; row++) {
      int x = column * 16;
      int y = 48 + row * 8;
      bool lit = ((column + row + (int)beatCount) % 2) == 0;
      if (lit && !discoPaused) {
        display.drawBox(x + 1, y + 1, 14, 6);
      } else {
        display.drawFrame(x + 1, y + 1, 14, 6);
      }
    }
  }
  display.setFont(u8g2_font_5x7_tr);
  if (discoPaused) {
    display.setDrawColor(0);
    display.drawBox(40, 28, 48, 10);
    display.setDrawColor(1);
    drawCentered(36, "PAUSED");
  } else if (beatCount % 2 == 0) {
    display.drawStr(2, 8, "DISCO");
  }
  display.sendBuffer();
}

const char* rickClipVideoPath = "/clip.vid";
const char* rickClipSoundPath = "/clip.snd";
const int rickFrameBytes = 1024;
File rickVideo;
MusicNote* rickNotes = nullptr;
int rickNoteCount = 0;
int rickFps = 10;
int rickFrameCount = 0;
int rickFrameShown = -1;
bool rickReady = false;
bool rickFinished = false;
unsigned long rickStart = 0;

void rickCleanup() {
  if (rickVideo) {
    rickVideo.close();
  }
  if (rickNotes != nullptr) {
    free(rickNotes);
    rickNotes = nullptr;
  }
  rickNoteCount = 0;
  rickReady = false;
}

bool rickLoadClip() {
  if (!LittleFS.begin(false)) {
    return false;
  }
  rickVideo = LittleFS.open(rickClipVideoPath, "r");
  if (!rickVideo) {
    return false;
  }
  uint8_t header[8];
  if (rickVideo.read(header, 8) != 8 || memcmp(header, "V1B1", 4) != 0) {
    rickVideo.close();
    return false;
  }
  rickFps = header[4] | (header[5] << 8);
  rickFrameCount = header[6] | (header[7] << 8);
  if (rickFps <= 0 || rickFrameCount <= 0) {
    rickVideo.close();
    return false;
  }

  File sound = LittleFS.open(rickClipSoundPath, "r");
  if (sound) {
    uint8_t soundHeader[6];
    if (sound.read(soundHeader, 6) == 6 && memcmp(soundHeader, "SND1", 4) == 0) {
      int count = soundHeader[4] | (soundHeader[5] << 8);
      rickNotes = (MusicNote*)malloc(sizeof(MusicNote) * count);
      if (rickNotes != nullptr) {
        int loaded = 0;
        uint8_t chunk[4];
        while (loaded < count && sound.read(chunk, 4) == 4) {
          rickNotes[loaded].frequency = chunk[0] | (chunk[1] << 8);
          rickNotes[loaded].durationMs = chunk[2] | (chunk[3] << 8);
          rickNotes[loaded].flags = 0;
          loaded++;
        }
        rickNoteCount = loaded;
      }
    }
    sound.close();
  }
  return true;
}

void rickStartPlayback() {
  rickFinished = false;
  rickFrameShown = -1;
  rickStart = millis();
  if (rickNotes != nullptr && rickNoteCount > 0) {
    musicStart(rickNotes, rickNoteCount, false);
  }
}

void rickInit() {
  rickCleanup();
  rickReady = rickLoadClip();
  if (rickReady) {
    rickStartPlayback();
  }
}

void rickDrawDancer(int centerX, unsigned long now) {
  float phase = now / 140.0f;
  int armOne = (int)(sin(phase) * 7);
  int armTwo = (int)(sin(phase + PI) * 7);
  int legOne = (int)(sin(phase * 0.5f) * 5);
  int bounce = (int)(fabs(sin(phase)) * 2);
  display.drawDisc(centerX, 18 - bounce, 4);
  display.drawLine(centerX, 22 - bounce, centerX, 38 - bounce);
  display.drawLine(centerX, 26 - bounce, centerX - 8, 26 - bounce + armOne);
  display.drawLine(centerX, 26 - bounce, centerX + 8, 26 - bounce + armTwo);
  display.drawLine(centerX, 38 - bounce, centerX - 5 + legOne, 52);
  display.drawLine(centerX, 38 - bounce, centerX + 5 + legOne, 52);
  display.drawHLine(centerX - 14, 53, 29);
}

void rickDrawInstructions(unsigned long now) {
  display.clearBuffer();
  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(4, 10, "VIDEO PLAYER");
  display.drawStr(4, 24, "NO CLIP FOUND");
  display.setFont(u8g2_font_4x6_tr);
  display.drawStr(4, 36, "ADD data/clip.vid");
  display.drawStr(4, 44, "AND data/clip.snd");
  display.drawStr(4, 52, "THEN RUN UPLOADFS");
  display.drawStr(4, 61, "SEE tools/README.md");
  rickDrawDancer(102, now);
  display.sendBuffer();
}

void rickUpdate() {
  unsigned long now = millis();
  if (!rickReady) {
    rickDrawInstructions(now);
    return;
  }
  if (rickFinished && buttonPressedEvent) {
    rickStartPlayback();
  }
  unsigned long elapsed = now - rickStart;
  int frame = (int)((unsigned long long)elapsed * rickFps / 1000ULL);
  if (frame >= rickFrameCount) {
    frame = rickFrameCount - 1;
    if (!rickFinished) {
      rickFinished = true;
      rickFrameShown = -1;
      musicStop();
    }
  }
  if (frame == rickFrameShown && !rickFinished) {
    return;
  }
  if (rickFinished && rickFrameShown == frame) {
    return;
  }
  uint8_t* buffer = display.getBufferPtr();
  rickVideo.seek(8 + (size_t)frame * rickFrameBytes);
  if (rickVideo.read(buffer, rickFrameBytes) != rickFrameBytes) {
    rickFinished = true;
  }
  rickFrameShown = frame;
  if (rickFinished) {
    display.setFont(u8g2_font_5x7_tr);
    display.setDrawColor(0);
    display.drawBox(20, 26, 88, 12);
    display.setDrawColor(1);
    display.drawFrame(20, 26, 88, 12);
    drawCentered(35, "PRESS TO REPLAY");
  }
  display.sendBuffer();
}



NimBLEHIDDevice* mouseHid = nullptr;
NimBLECharacteristic* mouseInputReport = nullptr;
NimBLEServer* mouseServer = nullptr;
bool mouseBleStarted = false;
bool mouseWasConnected = false;
bool mouseClickPending = false;

static const uint8_t mouseReportMap[] = {
  0x05, 0x01,       // Usage Page (Generic Desktop)
  0x09, 0x02,       // Usage (Mouse)
  0xA1, 0x01,       // Collection (Application)
  0x85, 0x01,       // Report ID 1
  0x09, 0x01,       // Usage (Pointer)
  0xA1, 0x00,       // Collection (Physical)
  0x05, 0x09,       // Usage Page (Button)
  0x19, 0x01,       // Usage Minimum (Button 1)
  0x29, 0x03,       // Usage Maximum (Button 3)
  0x15, 0x00,       // Logical Minimum (0)
  0x25, 0x01,       // Logical Maximum (1)
  0x95, 0x03,       // Report Count (3)
  0x75, 0x01,       // Report Size (1)
  0x81, 0x02,       // Input (Data, Variable, Absolute)
  0x95, 0x01,       // Report Count (1)
  0x75, 0x05,       // Report Size (5)
  0x81, 0x01,       // Input (Constant)
  0x05, 0x01,       // Usage Page (Generic Desktop)
  0x09, 0x30,       // Usage (X)
  0x09, 0x31,       // Usage (Y)
  0x09, 0x38,       // Usage (Wheel)
  0x15, 0x81,       // Logical Minimum (-127)
  0x25, 0x7F,       // Logical Maximum (127)
  0x75, 0x08,       // Report Size (8)
  0x95, 0x03,       // Report Count (3)
  0x81, 0x06,       // Input (Data, Variable, Relative)
  0xC0,             // End Collection
  0xC0              // End Collection
};

void mouseSendReport(uint8_t buttons, int8_t moveX, int8_t moveY) {
  if (!mouseInputReport || !mouseServer || mouseServer->getConnectedCount() == 0) {
    return;
  }

  uint8_t report[4] = {
    buttons,
    (uint8_t)moveX,
    (uint8_t)moveY,
    0
  };

  mouseInputReport->setValue(report, sizeof(report));
  mouseInputReport->notify();
}

void mouseInit() {
  mouseClickPending = false;
  if (!mouseBleStarted) {
    NimBLEDevice::init("INPLACE V2");

    NimBLEDevice::setSecurityAuth(true, false, true);

    mouseServer = NimBLEDevice::createServer();
    mouseHid = new NimBLEHIDDevice(mouseServer);

    mouseInputReport = mouseHid->getInputReport(1);
    mouseHid->setManufacturer("INPLACE");
    mouseHid->setPnp(0x02, 0x303A, 0x1001, 0x0100);
    mouseHid->setHidInfo(0x00, 0x01);
    mouseHid->setReportMap((uint8_t*)mouseReportMap, sizeof(mouseReportMap));
    mouseHid->setBatteryLevel(100);

    mouseServer->start();

    NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();

    advertising->setAppearance(0x03C2);
    advertising->addServiceUUID(mouseHid->getHidService()->getUUID());
    advertising->setName("INPLACE V2");
    advertising->enableScanResponse(true);
    bool advertisingStarted = advertising->start();

    Serial.println(advertisingStarted
        ? "BLE advertising started successfully"
        : "BLE advertising FAILED");

    mouseBleStarted = true;
  } else if (NimBLEDevice::getAdvertising() &&
             !NimBLEDevice::getAdvertising()->isAdvertising() &&
             mouseServer->getConnectedCount() == 0) {
    NimBLEDevice::startAdvertising();
  }

  mouseWasConnected = mouseServer && mouseServer->getConnectedCount() > 0;
  beep(1300, 35);
}

void mouseUpdate() {
  bool connected = mouseServer && mouseServer->getConnectedCount() > 0;

  if (connected != mouseWasConnected) {
    mouseWasConnected = connected;
    beep(connected ? 1600 : 700, 35);
  }

  int moveX = 0;
  int moveY = 0;

  if (abs(stickX) > joystickDeadZone) {
    moveX = map(constrain(stickX, -2048, 2048), -2048, 2048, -12, 12);
  }
  if (abs(stickY) > joystickDeadZone) {
    moveY = map(constrain(stickY, -2048, 2048), -2048, 2048, -12, 12);
  }

  if (moveX != 0 || moveY != 0) {
    mouseSendReport(0, moveX, moveY);
  }

  if (buttonPressedEvent) {
    mouseClickPending = true;
  }
  if (mouseClickPending && !buttonDown && !longPressHandled) {
    mouseSendReport(1, 0, 0);
    delay(18);
    mouseSendReport(0, 0, 0);
    mouseClickPending = false;
  }

  display.clearBuffer();
  drawHeader("Hacker", connected ? "CONNECTED" : "PAIRING");
  display.setFont(u8g2_font_ncenB10_tr);
  drawCentered(30, connected ? "MOUSE READY" : "Hack");
  display.setFont(u8g2_font_5x7_tr);
  drawCentered(43, "INPLACE V2");
  drawCentered(55, "PRESS: LEFT CLICK");
  drawCentered(63, "HOLD: BACK TO MENU");
  display.sendBuffer();
}


typedef void (*AppFunction)();

struct MenuItem {
  const char* name;
  const char* category;
  int iconId;
  AppFunction init;
  AppFunction update;
};

MenuItem menuItems[] = {
  {"Hack", "TOOLS", 23, mouseInit, mouseUpdate},
  {"Torch", "TOOLS", 0, torchInit, torchUpdate},
  {"Stopwatch", "TOOLS", 1, stopwatchInit, stopwatchUpdate},
  {"Dice Roller", "TOOLS", 2, diceInit, diceUpdate},
  {"Sketch Pad", "TOOLS", 3, sketchInit, sketchUpdate},
  {"Color Scan", "SENSORS", 4, scannerInit, scannerUpdate},
  {"Theremin", "SENSORS", 6, thereminInit, thereminUpdate},
  {"Piano", "SOUND", 7, pianoInit, pianoUpdate},
  {"Metronome", "SOUND", 8, metronomeInit, metronomeUpdate},
  {"Disco", "SOUND", 21, discoInit, discoUpdate},
  {"Rick Roll", "VIDEO", 22, rickInit, rickUpdate},
  {"Settings", "SYSTEM", 16, settingsInit, settingsUpdate},
  {"Doom", "GAMES", 17, doomInit, doomUpdate},
  {"Subway Run", "GAMES", 18, subwayInit, subwayUpdate},
  {"Temple Run", "GAMES", 19, templeInit, templeUpdate},
  {"Tetris", "GAMES", 20, tetrisInit, tetrisUpdate},
  {"Color Match", "GAMES", 5, matchInit, matchUpdate},
  {"Snake", "GAMES", 9, snakeInit, snakeUpdate},
  {"Pong", "GAMES", 10, pongInit, pongUpdate},
  {"Breakout", "GAMES", 11, breakoutInit, breakoutUpdate},
  {"Flappy", "GAMES", 12, flappyInit, flappyUpdate},
  {"Dino Run", "GAMES", 13, dinoInit, dinoUpdate},
  {"Star Fight", "GAMES", 14, shooterInit, shooterUpdate},
  {"Reaction", "GAMES", 15, reactionInit, reactionUpdate}
};
const int menuCount = sizeof(menuItems) / sizeof(menuItems[0]);

const int listTop = 12;
const int itemHeight = 16;
const int visibleItems = 3;
int menuSelected = 0;
float menuScroll = 0;
float highlightY = listTop;

void drawIcon(int iconId, int x, int y) {
  switch (iconId) {
    case 0:
      display.drawCircle(x + 6, y + 5, 4);
      display.drawBox(x + 4, y + 9, 5, 2);
      display.drawPixel(x + 6, y);
      display.drawPixel(x + 1, y + 1);
      display.drawPixel(x + 11, y + 1);
      break;
    case 1:
      display.drawCircle(x + 6, y + 7, 5);
      display.drawLine(x + 6, y + 7, x + 6, y + 4);
      display.drawBox(x + 5, y, 3, 2);
      break;
    case 2:
      display.drawRFrame(x + 1, y + 1, 10, 10, 2);
      display.drawPixel(x + 4, y + 4);
      display.drawPixel(x + 7, y + 4);
      display.drawPixel(x + 4, y + 7);
      display.drawPixel(x + 7, y + 7);
      break;
    case 3:
      display.drawLine(x + 2, y + 10, x + 9, y + 3);
      display.drawLine(x + 3, y + 10, x + 10, y + 3);
      display.drawLine(x + 1, y + 11, x + 2, y + 10);
      break;
    case 4:
      drawTriangleOutline(x + 1, y + 10, x + 6, y + 1, x + 11, y + 10);
      display.drawPixel(x + 6, y + 6);
      break;
    case 5:
      display.drawCircle(x + 6, y + 6, 5);
      display.drawCircle(x + 6, y + 6, 2);
      break;
    case 6:
      for (int step = 0; step < 12; step++) {
        display.drawPixel(x + step, y + 6 + (int)(4 * sin(step * 0.9)));
      }
      break;
    case 7:
      display.drawFrame(x, y + 1, 12, 10);
      display.drawVLine(x + 4, y + 6, 5);
      display.drawVLine(x + 8, y + 6, 5);
      display.drawBox(x + 3, y + 1, 3, 5);
      display.drawBox(x + 7, y + 1, 3, 5);
      break;
    case 8:
      drawTriangleOutline(x + 2, y + 11, x + 10, y + 11, x + 6, y);
      display.drawLine(x + 6, y + 9, x + 9, y + 3);
      break;
    case 9:
      display.drawBox(x + 2, y + 1, 8, 2);
      display.drawBox(x + 2, y + 3, 2, 3);
      display.drawBox(x + 2, y + 5, 8, 2);
      display.drawBox(x + 8, y + 7, 2, 3);
      display.drawBox(x + 2, y + 9, 8, 2);
      break;
    case 10:
      display.drawBox(x + 1, y + 3, 2, 6);
      display.drawBox(x + 8, y + 5, 3, 3);
      display.drawPixel(x + 5, y + 6);
      break;
    case 11:
      display.drawBox(x, y + 1, 5, 3);
      display.drawBox(x + 6, y + 1, 5, 3);
      display.drawBox(x + 3, y + 5, 5, 3);
      display.drawBox(x + 2, y + 10, 8, 2);
      break;
    case 12:
      display.drawCircle(x + 5, y + 6, 4);
      display.drawPixel(x + 6, y + 5);
      display.drawBox(x + 9, y + 6, 3, 2);
      break;
    case 13:
      display.drawBox(x + 6, y + 1, 5, 4);
      display.drawBox(x + 4, y + 5, 6, 4);
      display.drawBox(x + 1, y + 7, 3, 2);
      display.drawBox(x + 4, y + 9, 2, 3);
      display.drawBox(x + 8, y + 9, 2, 3);
      break;
    case 14:
      display.drawTriangle(x + 1, y + 2, x + 1, y + 10, x + 11, y + 6);
      break;
    case 15:
      display.drawLine(x + 7, y, x + 3, y + 6);
      display.drawLine(x + 3, y + 6, x + 8, y + 6);
      display.drawLine(x + 8, y + 6, x + 4, y + 11);
      break;
    case 17:
      display.drawBox(x + 2, y + 3, 8, 7);
      display.drawLine(x + 2, y + 3, x, y);
      display.drawLine(x + 9, y + 3, x + 11, y);
      display.setDrawColor(0);
      display.drawPixel(x + 4, y + 5);
      display.drawPixel(x + 7, y + 5);
      display.drawHLine(x + 4, y + 8, 4);
      display.setDrawColor(1);
      break;
    case 18:
      display.drawFrame(x + 1, y + 1, 10, 9);
      display.drawHLine(x + 1, y + 4, 10);
      display.drawPixel(x + 4, y + 7);
      display.drawPixel(x + 7, y + 7);
      display.drawBox(x + 2, y + 10, 2, 2);
      display.drawBox(x + 8, y + 10, 2, 2);
      break;
    case 19:
      display.drawBox(x, y + 9, 12, 3);
      display.drawBox(x + 2, y + 6, 8, 3);
      display.drawBox(x + 4, y + 3, 4, 3);
      display.drawBox(x + 5, y, 2, 3);
      break;
    case 20:
      display.drawBox(x + 4, y, 4, 4);
      display.drawBox(x, y + 4, 12, 4);
      display.drawBox(x, y + 8, 4, 4);
      display.drawBox(x + 8, y + 8, 4, 4);
      break;
    case 21:
      display.drawVLine(x + 6, y, 2);
      display.drawCircle(x + 6, y + 7, 5);
      display.drawHLine(x + 1, y + 7, 11);
      display.drawVLine(x + 6, y + 2, 10);
      display.drawVLine(x + 3, y + 4, 6);
      display.drawVLine(x + 9, y + 4, 6);
      break;
    case 22:
      display.drawFrame(x, y + 1, 12, 10);
      display.drawTriangle(x + 4, y + 3, x + 4, y + 9, x + 9, y + 6);
      break;
    case 23:
      display.drawCircle(x + 6, y + 6, 5);
      display.drawBox(x + 4, y + 4, 4, 4);
      display.drawLine(x + 6, y + 1, x + 6, y + 11);
      break;
    default:
      display.drawCircle(x + 6, y + 6, 3);
      display.drawBox(x + 5, y, 2, 2);
      display.drawBox(x + 5, y + 10, 2, 2);
      display.drawBox(x, y + 5, 2, 2);
      display.drawBox(x + 10, y + 5, 2, 2);
      break;
  }
}

void drawMenu() {
  float targetScroll = constrain(menuSelected - 1, 0, menuCount - visibleItems);
  menuScroll += (targetScroll - menuScroll) * 0.4;
  float targetHighlight = listTop + (menuSelected - targetScroll) * itemHeight;
  highlightY += (targetHighlight - highlightY) * 0.5;

  char counter[12];
  snprintf(counter, sizeof(counter), "%02d/%02d", menuSelected + 1, menuCount);
  display.clearBuffer();
  display.setDrawColor(1);
  display.drawBox(0, 0, screenWidth, 11);
  display.setDrawColor(0);
  display.setFont(u8g2_font_5x7_tr);
  display.drawStr(4, 8, menuItems[menuSelected].category);
  display.drawStr(screenWidth - display.getStrWidth(counter) - 4, 8, counter);
  display.setDrawColor(1);
  display.drawVLine(0, 11, 53);
  display.drawVLine(screenWidth - 1, 11, 53);
  display.drawHLine(0, screenHeight - 1, screenWidth);

  display.setClipWindow(1, listTop, 122, listTop + visibleItems * itemHeight);
  display.setFont(u8g2_font_helvB10_tr);
  for (int index = 0; index < menuCount; index++) {
    int y = listTop + (int)((index - menuScroll) * itemHeight);
    if (y < listTop - itemHeight || y > listTop + visibleItems * itemHeight) {
      continue;
    }
    drawIcon(menuItems[index].iconId, 6, y + 2);
    display.drawStr(24, y + 13, menuItems[index].name);
  }
  display.setDrawColor(2);
  display.drawRBox(2, (int)highlightY, 119, itemHeight, 3);
  display.setDrawColor(1);
  u8g2_SetMaxClipWindow(display.getU8g2());

  for (int y = 13; y < 59; y += 3) {
    display.drawPixel(125, y);
  }
  int thumbHeight = max(6, 46 * visibleItems / menuCount);
  int thumbY = 13 + (int)((46 - thumbHeight) * menuScroll / (menuCount - visibleItems));
  display.drawBox(124, thumbY, 3, thumbHeight);
  display.sendBuffer();
}

void playTransition() {
  display.setDrawColor(0);
  for (int step = 1; step <= 8; step++) {
    for (int bar = 0; bar < 8; bar++) {
      display.drawBox(0, bar * 8, screenWidth, step);
    }
    display.sendBuffer();
  }
  display.setDrawColor(1);
}

void leaveApp() {
  musicStop();
  rickCleanup();
  stopTone();
  setTorch(0);
  ledOffTime = 0;
  digitalWrite(ledPin, LOW);
  currentApp = -1;
  beep(500, 30);
}

void runMenu() {
  if (stickEventY != 0) {
    menuSelected = (menuSelected + stickEventY + menuCount) % menuCount;
    beep(1200, 10);
  }
  if (buttonPressedEvent) {
    beep(1800, 30);
    playTransition();
    currentApp = menuSelected;
    menuItems[currentApp].init();
    return;
  }
  drawMenu();
}

void setup() {
  Serial.begin(115200);
  pinMode(buttonPin, INPUT_PULLUP);
  pinMode(ledPin, OUTPUT);
  pinMode(torchPin, OUTPUT);
  pinMode(speakerPin, OUTPUT);
  digitalWrite(ledPin, LOW);
  digitalWrite(speakerPin, LOW);
  setTorch(0);
  analogReadResolution(12);

  Wire.begin();
  display.begin();
  display.setBusClock(400000);
  display.setContrast(contrastLevel);
  colorSensorFound = colorSensor.begin();
  Serial.println(colorSensorFound ? "TCS34725: OK" : "TCS34725: not found");

  xTaskCreate(musicTaskFunction, "music", 4096, nullptr, 2, &musicTaskHandle);
  showSplash();
  calibrateStick();
  randomSeed(micros());
  lastFrameTime = millis();
}

void loop() {
  unsigned long now = millis();
  if (now - lastFrameTime < (unsigned long)frameIntervalMs) {
    return;
  }
  lastFrameTime = now;

  if (ledOffTime != 0 && now >= ledOffTime) {
    digitalWrite(ledPin, LOW);
    ledOffTime = 0;
  }

  updateInput();

  if (currentApp < 0) {
    runMenu();
    return;
  }
  if (buttonLongEvent) {
    leaveApp();
    return;
  }
  menuItems[currentApp].update();
}