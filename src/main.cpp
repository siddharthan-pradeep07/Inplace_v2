#include <Arduino.h>
#include <Wire.h>
#include <stdarg.h>
#include <math.h>
#include <U8g2lib.h>
#include <Adafruit_TCS34725.h>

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
  "..#..........#..",
  "..##........##..",
  "..###.####.###..",
  "...##########...",
  "..############..",
  "..##--####--##..",
  "..##--####--##..",
  "..############..",
  "...#-#-##-#-#...",
  "...##########...",
  "..############..",
  ".##############.",
  "###.########.###",
  "##..########..##",
  "#...###..###...#",
  "....###..###...."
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
    doomPickups[index].kind = (index % 2 == 0) ? doomKindHealth : doomKindAmmo;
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
        doomHealth = min(100, doomHealth + 25);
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

typedef void (*AppFunction)();

struct MenuItem {
  const char* name;
  const char* category;
  int iconId;
  AppFunction init;
  AppFunction update;
};

MenuItem menuItems[] = {
  {"Torch", "TOOLS", 0, torchInit, torchUpdate},
  {"Stopwatch", "TOOLS", 1, stopwatchInit, stopwatchUpdate},
  {"Dice Roller", "TOOLS", 2, diceInit, diceUpdate},
  {"Sketch Pad", "TOOLS", 3, sketchInit, sketchUpdate},
  {"Color Scan", "SENSORS", 4, scannerInit, scannerUpdate},
  {"Theremin", "SENSORS", 6, thereminInit, thereminUpdate},
  {"Piano", "SOUND", 7, pianoInit, pianoUpdate},
  {"Metronome", "SOUND", 8, metronomeInit, metronomeUpdate},
  {"Settings", "SYSTEM", 16, settingsInit, settingsUpdate},
  {"Doom", "GAMES", 17, doomInit, doomUpdate},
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
