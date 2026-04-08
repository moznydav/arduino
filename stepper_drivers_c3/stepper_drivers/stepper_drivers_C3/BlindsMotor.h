#ifndef BLINDS_MOTOR_H
#define BLINDS_MOTOR_H

#include <Arduino.h>

class BlindsMotor {
  public:
    // Constructor
    BlindsMotor(int stepPin, int dirPin, int enPin, int ledPin);

    // Setup
    void begin();
    void setLimits(long minPos, long maxPos);
    void setPosition(long currentPos);
    long getPosition();

    // Driver Control
    void enableDriver();
    void disableDriver();

    // Movement Commands
    void moveUp();
    void moveDown();
    void moveTo(long target);
    void stop();

    // Main Update Loop (Call this as fast as possible in loop())
    bool update();

    // Diagnostics
    String getCurrentStateString();

  private:
    // --- PINS ---
    int _pinStep;
    int _pinDir;
    int _pinEn;
    int _pinLed;

    // --- CONFIGURATION ---
    bool _ledActiveLow = true;       // Set true if LED turns on with LOW
    bool _driverEnableActive = LOW;   // Standard drivers (A4988/DRV8825) enable on LOW
    unsigned long _idleTimeout = 10000; // Disable motor after 10s of inactivity

    // --- ACCELERATION & SPEED SETTINGS ---
    // These replace the fixed speed setting.
    // 400us interval = approx 2500 steps/sec (Fast)
    // 2000us interval = approx 500 steps/sec (Slow start)
    unsigned long _minStepInterval = 100;    // Target max speed (Lower number = Faster)
    unsigned long _maxStepInterval = 2000;   // Starting speed (Higher number = Slower)
    unsigned long _currentStepInterval;      // Current dynamic speed
    unsigned long _rampRate = 2;             // How many micros to speed up per step

    // --- STATE TRACKING ---
    long _position = 0;
    long _targetPosition = -1;
    long _minPos = 0;
    long _maxPos = 1440000;
    
    enum MotorState {
      STOPPED,
      MOVING_UP,
      MOVING_DOWN,
      MOVING_GOTO
    };
    MotorState _currentState = STOPPED;

    // --- TIMING VARIABLES ---
    bool _driverEnabled = false;
    unsigned long _lastActionTime = 0; // For idle timeout
    unsigned long _lastStepTime = 0;   // For step pulse timing
    bool _stepPinHigh = false;         // To track square wave state
};

#endif