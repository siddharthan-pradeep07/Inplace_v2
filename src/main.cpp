#include <Arduino.h>
#include <Wire.h>
#include <stdarg.h>
#include <U8g2lib.h>
#include <Adafruit_TCS34725.h>

const int joystickXPin = D0;
const int joystickYPin = D1;
const int buttonPin = D2;
const int speakerPin = D6;
const int ledPin = D8;
const int led2pin = D7;

const int screenWidth = 128;
const int screenHeight = 64;
const int frameIntervalMs = 33;
const int joystickThreshold = 900;
const int joystickDeadZone = 250;
const int longPressMs = 700;
const int menuRepeatMs = 220;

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
bool buttonDown = false;
bool buttonPressedEvent = false;
bool buttonLongEvent = false;
bool longPressHandled = false;
unsigned long buttonPressStart = 0;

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

void updateInput() {
  int x;
  int y;
  readStick(x, y);
  stickX = x - centerX;
  stickY = y - centerY;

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

bool stickUp() { return stickY < -joystickThreshold; }
bool stickDown() { return stickY > joystickThreshold; }
bool stickLeft() { return stickX < -joystickThreshold; }
bool stickRight() { return stickX > joystickThreshold; }

void beep(int frequency, int durationMs) {
  tone(speakerPin, frequency);
  delay(durationMs);
  noTone(speakerPin);
}

void startTone(int frequency) {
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

void drawGameOver(int score) {
  char buffer[24];
  snprintf(buffer, sizeof(buffer), "Score: %d", score);
  display.clearBuffer();
  display.setFont(u8g2_font_ncenB10_tr);
  drawCentered(22, "GAME OVER");
  display.setFont(u8g2_font_6x10_tf);
  drawCentered(40, buffer);
  drawCentered(58, "Press to retry");
  display.sendBuffer();
}

void readSensor() {
  if (colorSensorFound) {
    colorSensor.getRawData(&rawRed, &rawGreen, &rawBlue, &rawClear);
  }
}

int normalizeColor(uint16_t channel) {
  if (rawClear == 0) {
    return 0;
  }
  int value = (long)channel * 255 / rawClear;
  return value > 255 ? 255 : value;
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

bool scannerHold = false;

void scannerInit() {
  scannerHold = false;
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
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(0, 9, "COLOR SCANNER");
  if (scannerHold) {
    display.drawStr(98, 9, "HOLD");
  }
  display.setFont(u8g2_font_ncenB14_tr);
  drawCentered(34, colorLabels[detected]);
  display.setFont(u8g2_font_6x10_tf);
  drawText(0, 48, "R%3d G%3d B%3d", normalizeColor(rawRed), normalizeColor(rawGreen), normalizeColor(rawBlue));
  drawText(0, 60, "%uK  %ulx", temperature, readLux());
  display.sendBuffer();
}

const int matchDurationMs = 30000;
const int matchHoldMs = 500;
int matchTarget = -1;
int matchScore = 0;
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
    drawGameOver(matchScore);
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
    playGameOverTone();
    return;
  }

  long timeLeft = matchEndTime - millis();
  int holdWidth = matchHoldStart == 0 ? 0 : (millis() - matchHoldStart) * 128 / matchHoldMs;
  holdWidth = constrain(holdWidth, 0, 128);

  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  drawText(0, 9, "COLOR MATCH   Score:%d", matchScore);
  display.setFont(u8g2_font_ncenB14_tr);
  drawCentered(32, colorLabels[matchTarget]);
  display.setFont(u8g2_font_6x10_tf);
  drawText(0, 46, "Seeing: %s", colorLabels[detected]);
  display.drawFrame(0, 50, 128, 6);
  display.drawBox(0, 50, holdWidth, 6);
  display.drawBox(0, 60, (int)(timeLeft * 128 / matchDurationMs), 3);
  display.sendBuffer();
}

bool thereminOn = true;
int lastFrequency = 0;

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
  } else {
    stopTone();
    lastFrequency = 0;
    digitalWrite(ledPin, LOW);
  }

  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(0, 9, "THEREMIN");
  display.drawStr(80, 9, thereminOn ? "SOUND ON" : "MUTED");
  display.drawFrame(0, 16, 128, 10);
  display.drawBox(0, 16, map(lux, 0, 600, 0, 128), 10);
  drawText(0, 42, "Pitch: %d Hz", frequency);
  drawText(0, 54, "Light: %d lx", lux);
  display.sendBuffer();
}

const int cellSize = 8;
const int gridColumns = 16;
const int gridRows = 7;
const int gridTop = 8;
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
    drawGameOver(snakeScore);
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
    int newX = snakeX[0] + snakeDirectionX;
    int newY = snakeY[0] + snakeDirectionY;
    bool outside = newX < 0 || newX >= gridColumns || newY < 0 || newY >= gridRows;
    bool eats = (newX == foodX && newY == foodY);
    int checkLength = eats ? snakeLength : snakeLength - 1;

    if (outside || snakeHits(newX, newY, checkLength)) {
      snakeOver = true;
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

  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  drawText(0, 7, "SNAKE  Score:%d", snakeScore);
  display.drawHLine(0, gridTop - 1, screenWidth);
  for (int index = 0; index < snakeLength; index++) {
    display.drawBox(snakeX[index] * cellSize + 1, gridTop + snakeY[index] * cellSize + 1, cellSize - 2, cellSize - 2);
  }
  display.drawFrame(foodX * cellSize + 1, gridTop + foodY * cellSize + 1, cellSize - 2, cellSize - 2);
  display.sendBuffer();
}

const int paddleHeight = 14;
const int paddleWidth = 3;
const int paddleX = 4;
const int ballSize = 3;
float ballX = 64;
float ballY = 32;
float ballVelocityX = 2.0;
float ballVelocityY = 1.4;
float paddleY = 25;
int pongScore = 0;
bool pongOver = false;

void pongServe() {
  ballX = 64;
  ballY = 32;
  ballVelocityX = 2.0;
  ballVelocityY = random(2) ? 1.4 : -1.4;
}

void pongInit() {
  pongScore = 0;
  pongOver = false;
  paddleY = 25;
  pongServe();
}

void pongUpdate() {
  if (pongOver) {
    drawGameOver(pongScore);
    if (buttonPressedEvent) {
      pongInit();
    }
    return;
  }

  if (abs(stickY) > joystickDeadZone) {
    paddleY += stickY / 300.0;
  }
  paddleY = constrain(paddleY, 0.0f, (float)(screenHeight - paddleHeight));

  ballX += ballVelocityX;
  ballY += ballVelocityY;

  if (ballY < 0) {
    ballY = 0;
    ballVelocityY = -ballVelocityY;
  }
  if (ballY > screenHeight - ballSize) {
    ballY = screenHeight - ballSize;
    ballVelocityY = -ballVelocityY;
  }
  if (ballX > screenWidth - ballSize - 1) {
    ballX = screenWidth - ballSize - 1;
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
      playGameOverTone();
      return;
    }
  }

  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  drawText(52, 9, "%d", pongScore);
  display.drawBox(paddleX, (int)paddleY, paddleWidth, paddleHeight);
  display.drawBox((int)ballX, (int)ballY, ballSize, ballSize);
  display.drawVLine(screenWidth - 1, 0, screenHeight);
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

  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.drawStr(0, 9, "REACTION");
  if (reactionBestMs > 0) {
    drawText(70, 9, "Best %lums", reactionBestMs);
  }
  if (reactionPhase == reactionIdle) {
    drawCentered(34, "Press to start");
    drawCentered(52, "Press when LED lights");
  } else if (reactionPhase == reactionWaiting) {
    display.setFont(u8g2_font_ncenB14_tr);
    drawCentered(42, "WAIT...");
  } else if (reactionPhase == reactionGo) {
    display.setFont(u8g2_font_ncenB14_tr);
    drawCentered(42, "GO!");
  } else if (reactionPhase == reactionResult) {
    display.setFont(u8g2_font_ncenB14_tr);
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "%lu ms", reactionLastMs);
    drawCentered(40, buffer);
    display.setFont(u8g2_font_6x10_tf);
    drawCentered(58, "Press to retry");
  } else {
    display.setFont(u8g2_font_ncenB10_tr);
    drawCentered(36, "TOO EARLY!");
    display.setFont(u8g2_font_6x10_tf);
    drawCentered(56, "Press to retry");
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
  display.sendBuffer();
}

typedef void (*AppFunction)();
const char* menuItems[] = {"Color Scanner", "Color Match", "Theremin", "Snake", "Pong", "Reaction", "Sketch"};
const int menuCount = 7;
AppFunction appInits[] = {scannerInit, matchInit, thereminInit, snakeInit, pongInit, reactionInit, sketchInit};
AppFunction appUpdates[] = {scannerUpdate, matchUpdate, thereminUpdate, snakeUpdate, pongUpdate, reactionUpdate, sketchUpdate};
int menuSelected = 0;
unsigned long lastMenuMove = 0;

void leaveApp() {
  stopTone();
  ledOffTime = 0;
  digitalWrite(ledPin, LOW);
  currentApp = -1;
  beep(500, 30);
}

void runMenu() {
  if (millis() - lastMenuMove >= (unsigned long)menuRepeatMs) {
    if (stickDown()) {
      menuSelected = (menuSelected + 1) % menuCount;
      lastMenuMove = millis();
      beep(1200, 10);
    } else if (stickUp()) {
      menuSelected = (menuSelected + menuCount - 1) % menuCount;
      lastMenuMove = millis();
      beep(1200, 10);
    }
  }

  if (buttonPressedEvent) {
    currentApp = menuSelected;
    appInits[currentApp]();
    beep(1800, 40);
    return;
  }

  int top = constrain(menuSelected - 1, 0, menuCount - 4);
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.drawBox(0, 0, screenWidth, 11);
  display.setDrawColor(0);
  display.drawStr(2, 9, "MENU");
  display.drawStr(72, 9, "hold=back");
  display.setDrawColor(1);
  for (int row = 0; row < 4; row++) {
    int item = top + row;
    int rowY = 12 + row * 13;
    if (item == menuSelected) {
      display.drawBox(0, rowY, screenWidth, 13);
      display.setDrawColor(0);
    }
    display.drawStr(6, rowY + 10, menuItems[item]);
    display.setDrawColor(1);
  }
  display.sendBuffer();
}

void setup() {
  Serial.begin(115200);
  pinMode(buttonPin, INPUT_PULLUP);
  pinMode(ledPin, OUTPUT);
  pinMode(speakerPin, OUTPUT);
  digitalWrite(ledPin, LOW);
  digitalWrite(speakerPin, LOW);
  analogReadResolution(12);

  Wire.begin();
  display.begin();
  display.setBusClock(400000);
  colorSensorFound = colorSensor.begin();
  Serial.println(colorSensorFound ? "TCS34725: OK" : "TCS34725: not found");

  display.clearBuffer();
  display.setFont(u8g2_font_ncenB14_tr);
  drawCentered(30, "ARCADE");
  display.setFont(u8g2_font_6x10_tf);
  drawCentered(50, colorSensorFound ? "Sensor OK" : "Sensor missing");
  display.sendBuffer();

  beep(523, 100);
  beep(659, 100);
  beep(784, 150);
  delay(700);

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
  appUpdates[currentApp]();
}
