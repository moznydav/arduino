#include "BlindsMotor.h"

BlindsMotor::BlindsMotor(int stepPin, int dirPin, int enPin, int ledPin) {
  _pinStep = stepPin;
  _pinDir = dirPin;
  _pinEn = enPin;
  _pinLed = ledPin;
  
  // --- CONFIGURATION ---
  // 400us = Fast (Target Speed)
  // 2000us = Slow (Startup Speed)
  _minStepInterval = 100;   // Target Max Speed (Lower = Faster)
  _maxStepInterval = 2000;  // Start Speed (Higher = Slower start)
  _rampRate = 2;            // Acceleration: Decrease interval by 4us every step
  
  _currentStepInterval = _maxStepInterval; 
}

void BlindsMotor::begin() {
  pinMode(_pinStep, OUTPUT);
  pinMode(_pinDir, OUTPUT);
  pinMode(_pinEn, OUTPUT);
  pinMode(_pinLed, OUTPUT);

  digitalWrite(_pinStep, LOW);
  digitalWrite(_pinDir, LOW);
  
  // Start Disabled
  digitalWrite(_pinEn, !_driverEnableActive);
  
  // Initial LED State (OFF)
  digitalWrite(_pinLed, _ledActiveLow ? HIGH : LOW); 
  
  _driverEnabled = false;
  _lastActionTime = millis();
}

void BlindsMotor::setLimits(long minPos, long maxPos) {
  _minPos = minPos;
  _maxPos = maxPos;
}

void BlindsMotor::setPosition(long currentPos) {
  _position = currentPos;
}

long BlindsMotor::getPosition() {
  return _position;
}

void BlindsMotor::enableDriver() {
  if (!_driverEnabled) {
    digitalWrite(_pinEn, _driverEnableActive);
    // Turn LED ON (Sync with motor enable)
    digitalWrite(_pinLed, _ledActiveLow ? LOW : HIGH); 
    _driverEnabled = true;
    // Serial.println("🔄 Motor Enabled (LED ON)"); // Uncomment for debugging
  }
  _lastActionTime = millis();
}

void BlindsMotor::disableDriver() {
  if (_driverEnabled) {
    digitalWrite(_pinEn, !_driverEnableActive);
    // Turn LED OFF (Sync with motor disable)
    digitalWrite(_pinLed, _ledActiveLow ? HIGH : LOW);
    _driverEnabled = false;
    // Serial.println("💤 Motor Disabled (LED OFF)"); // Uncomment for debugging
  }
}

void BlindsMotor::stop() {
  _currentState = STOPPED;
  _targetPosition = -1;
  _lastActionTime = millis(); // Reset idle timer
}

// --- COMMANDS ---

void BlindsMotor::moveUp() {
  _currentState = MOVING_UP;
  _currentStepInterval = _maxStepInterval; // Reset speed to slow (Soft Start)
  enableDriver();
}

void BlindsMotor::moveDown() {
  _currentState = MOVING_DOWN;
  _currentStepInterval = _maxStepInterval; // Reset speed to slow (Soft Start)
  enableDriver();
}

void BlindsMotor::moveTo(long target) {
  _targetPosition = constrain(target, _minPos, _maxPos);
  
  if (_targetPosition != _position) {
     _currentState = MOVING_GOTO;
     _currentStepInterval = _maxStepInterval; // Reset speed to slow (Soft Start)
     enableDriver();
  } else {
    stop(); // Already there
  }
}

// --- MAIN LOOP UPDATE ---

bool BlindsMotor::update() {
  unsigned long nowMillis = millis();
  unsigned long nowMicros = micros();

  // 1. Check Idle Timeout
  if (_currentState == STOPPED && _driverEnabled) {
    if (nowMillis - _lastActionTime > _idleTimeout) {
      disableDriver();
    }
    return false;
  }

  // 2. If Stopped, do nothing
  if (_currentState == STOPPED) return false;

  _lastActionTime = nowMillis; // Still active

  // 3. Determine Direction
  int direction = 0; // 1 = UP, -1 = DOWN
  
  if (_currentState == MOVING_UP) direction = 1;
  else if (_currentState == MOVING_DOWN) direction = -1;
  else if (_currentState == MOVING_GOTO) {
    if (_targetPosition > _position) direction = 1;
    else if (_targetPosition < _position) direction = -1;
    else {
      stop(); // Reached target
      return false;
    }
  }

  // 4. Set Dir Pin
  if (direction == 1) digitalWrite(_pinDir, LOW);
  else digitalWrite(_pinDir, HIGH);

  // 5. Check Limits
  long nextPos = _position + direction;
  if (nextPos < _minPos || nextPos > _maxPos) {
    // Serial.println("🚫 Limit Reached");
    stop();
    return false;
  }

  // 6. Generate Step Pulse WITH ACCELERATION
  if (!_stepPinHigh) {
    // Check if enough time has passed based on CURRENT dynamic speed
    if (nowMicros - _lastStepTime >= (_currentStepInterval - 5)) {
      
      digitalWrite(_pinStep, HIGH);
      _stepPinHigh = true;
      _lastStepTime = nowMicros;
      _position += direction;
      
      // --- ACCELERATION LOGIC ---
      // If we are currently slower (higher interval) than max speed (min interval), speed up!
      if (_currentStepInterval > _minStepInterval) {
        _currentStepInterval -= _rampRate;
        // Safety check to not overshoot max speed
        if (_currentStepInterval < _minStepInterval) {
            _currentStepInterval = _minStepInterval;
        }
      }
      // ---------------------------

      // Check GOTO Arrival
      if (_currentState == MOVING_GOTO && _position == _targetPosition) {
        stop();
      }
      return true; // Position changed!
    }
  } else {
    // Pulse width (keep at 5us minimum)
    if (nowMicros - _lastStepTime >= 5) {
      digitalWrite(_pinStep, LOW);
      _stepPinHigh = false;
    }
  }

  return false;
}

String BlindsMotor::getCurrentStateString() {
  if (_currentState == STOPPED) return "STOP";
  if (_currentState == MOVING_UP) return "UP";
  if (_currentState == MOVING_DOWN) return "DOWN";
  if (_currentState == MOVING_GOTO) return "GOTO";
  return "UNKNOWN";
}