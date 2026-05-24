// --- Pins ---
const int TRIG_PIN = 11;
const int ECHO_PIN = 12;  
const int RPWM = 9; 
const int LPWM = 10;
const int CURRENT_PIN = A0;
const int PAUSE_PIN = 2; 

// --- Timers & Thresholds ---
const int DIST_LIMIT = 9;         // Start compression if trash is closer than 9cm
const float FULL_THRESHOLD = 4.0; // ALERT TRIGGER: Bin is full if level <= 4cm
const unsigned long CONFIRM_TIME  = 5000;  // 5s stable trigger before starting
const unsigned long EXTEND_TIME   = 35000; 
const unsigned long HOLD_TIME     = 15000; 
const unsigned long RETRACT_TIME  = 35000; 
const unsigned long COOLDOWN_TIME = 20000; 
const unsigned long STABLE_CHECK  = 3000;  // 3s check after cycle to confirm level

// --- State Machine ---
enum State {IDLE, EXTENDING, HOLD, RETRACTING, COOLDOWN, PAUSED};
State systemState = IDLE;
State previousState = IDLE; 

unsigned long stateStartTime = 0;
unsigned long thresholdStartTime = 0;
unsigned long pauseStartTime = 0;
unsigned long lastPrintTime = 0;

// Logic Variables
bool isThresholdBreached = false;
bool needsCollection = false; // The System LATCH (Lock-out)
float distAfterSum = 0;
int sampleCount = 0;

void setup() {
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(RPWM, OUTPUT);
  pinMode(LPWM, OUTPUT);
  pinMode(PAUSE_PIN, INPUT_PULLUP); 
  
  Serial.begin(9600);
  Serial.println("--- SMART CITY NODE 402: READY ---");
}

void loop() {
  float distance = getDistance();
  float current = getCurrent();
  bool isButtonPressed = (digitalRead(PAUSE_PIN) == LOW);

  // --- 1. PAUSE / RESUME LOGIC ---
  if (isButtonPressed && systemState != PAUSED) {
    stopMotor();
    previousState = systemState; 
    pauseStartTime = millis();   
    systemState = PAUSED;
  }

  if (!isButtonPressed && systemState == PAUSED) {
    unsigned long pauseDuration = millis() - pauseStartTime;
    stateStartTime += pauseDuration; 
    thresholdStartTime += pauseDuration; 
    systemState = previousState; 
  }

  // --- 2. MAIN STATE MACHINE ---
  if (systemState != PAUSED) {
    switch (systemState) {
      
      case IDLE:
        stopMotor();
        // Trigger only if under 9cm AND the system isn't already locked (FULL)
        if (distance > 2 && distance < DIST_LIMIT && !needsCollection) {
          if (!isThresholdBreached) { thresholdStartTime = millis(); isThresholdBreached = true; }
          if (millis() - thresholdStartTime >= CONFIRM_TIME) {
            stateStartTime = millis();
            systemState = EXTENDING;
            isThresholdBreached = false;
          }
        } else { isThresholdBreached = false; }
        break;

      case EXTENDING:
        moveForward();
        if (millis() - stateStartTime > 2000 && current > 2) goToHold();
        if (millis() - stateStartTime > EXTEND_TIME) goToHold();
        break;

      case HOLD:
        stopMotor();
        if (millis() - stateStartTime > HOLD_TIME) {
          stateStartTime = millis();
          systemState = RETRACTING;
        }
        break;

      case RETRACTING:
        moveBackward();
        if (millis() - stateStartTime > RETRACT_TIME) {
          stateStartTime = millis();
          systemState = COOLDOWN;
          distAfterSum = 0; // Prepare for averaging
          sampleCount = 0;
        }
        break;

      case COOLDOWN:
        stopMotor();
        if (millis() - stateStartTime > COOLDOWN_TIME) {
          // Enter the 3-second validation window
          if (!isThresholdBreached) { thresholdStartTime = millis(); isThresholdBreached = true; }
          
          if (millis() - thresholdStartTime < STABLE_CHECK) {
            // Sampling distance while waiting (ignore error spikes)
            if (distance < 50) { 
              distAfterSum += distance;
              sampleCount++;
            }
          } 
          else {
            // TIMER ENDED: Calculate final result
            float distAfterAvg = (sampleCount > 0) ? (distAfterSum / sampleCount) : distance;
            
            // --- SIMPLE THRESHOLD ALERT ---
            if (distAfterAvg <= FULL_THRESHOLD) {
              needsCollection = true; // LOCK THE SYSTEM
            }
            
            isThresholdBreached = false;
            systemState = IDLE;
          }
        }
        break;
    }
  }

  // --- 3. LOGGING (Every 2 seconds) ---
  if (millis() - lastPrintTime >= 2000) {
    logToGateway(distance, current);
    lastPrintTime = millis();
  }
}

// Helper Functions
void goToHold() { stopMotor(); stateStartTime = millis(); systemState = HOLD; }

float getDistance() {
  digitalWrite(TRIG_PIN, LOW); delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long duration = pulseIn(ECHO_PIN, HIGH, 25000); 
  float d = (duration * 0.0343) / 2;
  return (d <= 0) ? 999 : d;
}

float getCurrent() {
  float avgADC = 0;
  for(int i=0; i<50; i++) avgADC += analogRead(A0);
  avgADC /= 50.0;
  return abs(((avgADC / 1023.0 * 5.0) - 2.50) / 0.100);
}

void moveForward()  { digitalWrite(RPWM, HIGH); digitalWrite(LPWM, LOW);  }
void moveBackward() { digitalWrite(RPWM, LOW);  digitalWrite(LPWM, HIGH); }
void stopMotor()    { digitalWrite(RPWM, LOW);  digitalWrite(LPWM, LOW);  }

void logToGateway(float d, float c) {
  Serial.print("LOG: ");
  Serial.print(d); Serial.print("cm | ");
  Serial.print(c); Serial.print("A | State: ");
  const char* stateNames[] = {"IDLE", "EXTENDING", "HOLD", "RETRACTING", "COOLDOWN", "PAUSED"};
  Serial.print(stateNames[systemState]);
  Serial.print(" | Alert: "); 
  Serial.println(needsCollection ? "FULL" : "OK");
}