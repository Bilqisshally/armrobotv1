#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <ESP32Servo.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

// --- KONFIGURASI WI-FI (MODE AP) ---
const char* ssid = "RobotArm";       
const char* password = "12345678"; 

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

// --- INISIALISASI SERVO & PIN ---
Servo servoBase;   
Servo servoBahu;   
Servo servoSiku;   
Servo servoCapit;  

const int pinBase  = 16;
const int pinBahu  = 17;
const int pinSiku  = 18;
const int pinCapit = 19;

struct ServoCommand {
  int id;
  int pos;
};
QueueHandle_t servoQueue;

// --- HALAMAN HTML ---
const char* htmlPage = R"=====(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no">
  <title>Robot Arm HMI Pendant</title>
  <style>
    body { font-family: 'Segoe UI', Tahoma, Geneva, sans-serif; text-align: center; background-color: #1e272e; color: #d2dae2; margin: 0; padding: 15px; touch-action: manipulation; }
    h2 { margin-top: 0; color: #0fbcf9; font-size: 22px; }
    #status { font-weight: bold; margin-bottom: 15px; font-size: 13px; color: #ff3f34; background: #2c3e50; padding: 5px; border-radius: 5px; display: inline-block; }
    .dashboard { display: flex; flex-direction: column; align-items: center; gap: 20px; max-width: 600px; margin: 0 auto; }
    
    .slider-panel { display: flex; justify-content: center; gap: 40px; background: #34495e; padding: 25px 20px; border-radius: 12px; width: 100%; box-sizing: border-box; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }
    .slider-col { display: flex; flex-direction: column; align-items: center; width: 100%; }
    
    /* CSS Slider Vertikal (Bahu, Siku, Capit) */
    input[type=range].v-slider {
      -webkit-appearance: slider-vertical; 
      appearance: slider-vertical;
      width: 30px; height: 180px; margin: 15px 0; background: #485460; outline: none; border-radius: 10px;
    }
    
    /* CSS Slider Horizontal (Base) */
    input[type=range].h-slider {
      -webkit-appearance: none;
      appearance: none;
      width: 100%; height: 30px; margin: 15px 0; background: #485460; outline: none; border-radius: 10px;
    }
    input[type=range].h-slider::-webkit-slider-thumb {
      -webkit-appearance: none; appearance: none; width: 30px; height: 30px; border-radius: 50%; background: #0fbcf9; cursor: pointer;
    }
    
    .btn-panel { display: flex; flex-direction: column; gap: 15px; width: 100%; box-sizing: border-box; }
    .base-controls { display: flex; flex-direction: column; align-items: center; background: #34495e; padding: 20px; border-radius: 12px; box-shadow: 0 4px 6px rgba(0,0,0,0.3); }
    
    .btn { flex: 1; padding: 18px 0; font-size: 16px; font-weight: bold; color: white; border: none; border-radius: 8px; cursor: pointer; user-select: none; outline: none; transition: background 0.1s; }
    .btn:active { transform: scale(0.97); }
    .btn-red { background: #ff3f34; }
    .btn-green { background: #0be881; }

    .val-badge { background: #1e272e; padding: 4px 10px; border-radius: 8px; font-size: 14px; color: #0fbcf9; border: 1px solid #485460; margin-top: 5px; font-variant-numeric: tabular-nums; }
    .label-title { font-weight: bold; color: #d2dae2; font-size: 13px; letter-spacing: 1px; }
  </style>
</head>
<body>
  <h2>HMI Teleoperation Panel</h2>
  <div id="status">Koneksi: Disconnected</div>

  <div class="dashboard">
    <div class="slider-panel">
      <div class="slider-col">
        <span class="label-title">BAHU</span>
        <input type="range" class="v-slider" min="20" max="160" value="60" oninput="updateSlider(1, this.value)">
        <span class="val-badge" id="v1">60&deg;</span>
      </div>
      <div class="slider-col">
        <span class="label-title">SIKU</span>
        <input type="range" class="v-slider" min="90" max="180" value="110" oninput="updateSlider(2, this.value)">
        <span class="val-badge" id="v2">110&deg;</span>
      </div>
      <div class="slider-col">
        <span class="label-title">CAPIT</span>
        <input type="range" class="v-slider" min="5" max="60" value="5" id="sliderCapit" oninput="updateCapitManual(this.value)">
        <span class="val-badge" id="v3">0&deg;</span>
      </div>
    </div>

    <div class="btn-panel">
      <div class="base-controls">
        <span class="label-title">BASE (Kiri/Kanan)</span>
        <input type="range" class="h-slider" min="0" max="180" value="90" oninput="updateSlider(0, this.value)">
        <span class="val-badge" id="v0">90&deg;</span>
      </div>
      
      <button id="btnCapit" class="btn btn-green" onpointerdown="toggleCapitMacro(event)">Buka Cepat (60&deg;)</button>
    </div>
  </div>

  <script>
    var ws = new WebSocket('ws://' + location.hostname + '/ws');
    
    ws.onopen = function () {
      document.getElementById('status').innerText = 'Koneksi: Connected (AP Direct Mode)';
      document.getElementById('status').style.color = '#0be881';
    };
    ws.onclose = function () {
      document.getElementById('status').innerText = 'Koneksi: Disconnected';
      document.getElementById('status').style.color = '#ff3f34';
    };

    // Sinkronisasi posisi memori dengan nilai setup fisik terbaru
    let targetPos = [90, 60, 110, 5]; 
    let lastSent = [90, 60, 110, 5];

    // Fungsi update universal untuk Base, Bahu, Siku
    function updateSlider(id, val) {
      targetPos[id] = parseInt(val);
      document.getElementById('v' + id).innerText = val + '\xB0';
    }

    // Fungsi update khusus capit via slider visual
    function updateCapitManual(val) {
      targetPos[3] = parseInt(val);
      document.getElementById('v3').innerText = val + '\xB0';
      
      let btn = document.getElementById('btnCapit');
      if(val < 30) {
         capitTerbuka = false;
         btn.innerText = "Buka Cepat (60\xB0)"; btn.className = "btn btn-green";
      } else {
         capitTerbuka = true;
         btn.innerText = "Tutup Cepat (0\xB0)"; btn.className = "btn btn-red";
      }
    }

    // Logika tombol makro disesuaikan karena posisi awal adalah tertutup
    let capitTerbuka = false; 
    function toggleCapitMacro(e) {
      e.preventDefault(); 
      capitTerbuka = !capitTerbuka;
      let btn = document.getElementById('btnCapit');
      let sliderC = document.getElementById('sliderCapit');
      
      if(capitTerbuka) {
        targetPos[3] = 60; // Buka Lebar
        btn.innerText = "Tutup Cepat (0\xB0)"; btn.className = "btn btn-red";
      } else {
        targetPos[3] = 0;  // Tutup Rapat
        btn.innerText = "Buka Cepat (60\xB0)"; btn.className = "btn btn-green";
      }
      
      sliderC.value = targetPos[3];
      document.getElementById('v3').innerText = targetPos[3] + '\xB0';
      
      if(ws.readyState === WebSocket.OPEN) {
        ws.send("3:" + targetPos[3]);
        lastSent[3] = targetPos[3];
      }
    }

    // Engine Sinkronisasi (40 FPS)
    setInterval(() => {
      if(ws.readyState === WebSocket.OPEN) {
        for(let i=0; i<=3; i++) {
          let pos = Math.round(targetPos[i]);
          if(pos !== lastSent[i]) {
            ws.send(i + ":" + pos);
            lastSent[i] = pos;
          }
        }
      }
    }, 25);
  </script>
</body>
</html>
)=====";

// --- TASK FREERTOS: MOTOR ENGINE ---
void motorTask(void *pvParameters) {
  ServoCommand cmd;
  for (;;) {
    if (xQueueReceive(servoQueue, &cmd, portMAX_DELAY) == pdPASS) {
      if (cmd.id == 0) servoBase.write(cmd.pos);
      else if (cmd.id == 1) servoBahu.write(cmd.pos);
      else if (cmd.id == 2) servoSiku.write(cmd.pos);
      else if (cmd.id == 3) servoCapit.write(cmd.pos);
    }
  }
}

// --- FUNGSI CALLBACK ASYNC WEBSOCKET ---
void onEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_DATA) {
    AwsFrameInfo *info = (AwsFrameInfo*)arg;
    if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
      data[len] = 0; 
      ServoCommand cmd;
      if (sscanf((char*)data, "%d:%d", &cmd.id, &cmd.pos) == 2) {
        
        // --- Proteksi Hardware Spesifik ---
        if(cmd.id == 0) { if(cmd.pos > 180) cmd.pos = 180; if(cmd.pos < 0) cmd.pos = 0; } 
        else if(cmd.id == 1) { if(cmd.pos > 160) cmd.pos = 160; if(cmd.pos < 20) cmd.pos = 20; } 
        else if(cmd.id == 2) { if(cmd.pos > 180) cmd.pos = 180; if(cmd.pos < 90) cmd.pos = 90; } 
        else if(cmd.id == 3) { if(cmd.pos > 60) cmd.pos = 60; if(cmd.pos < 5) cmd.pos = 5; }

        if(cmd.id >= 0 && cmd.id <= 3) {
           if (cmd.id == 3) {
             xQueueSendToFront(servoQueue, &cmd, (TickType_t)10);
           } else {
             xQueueSend(servoQueue, &cmd, 0); 
           }
        }
      }
    }
  }
}

void setup() {
  Serial.begin(115200);

  servoQueue = xQueueCreate(60, sizeof(ServoCommand));

  ESP32PWM::allocateTimer(0); ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2); ESP32PWM::allocateTimer(3);

  servoBase.setPeriodHertz(50); servoBahu.setPeriodHertz(50);
  servoSiku.setPeriodHertz(50); servoCapit.setPeriodHertz(50);

  servoBase.attach(pinBase, 500, 2400); servoBahu.attach(pinBahu, 500, 2400);
  servoSiku.attach(pinSiku, 500, 2400); servoCapit.attach(pinCapit, 500, 2400);
  
  // Posisi Standby Awal (Disesuaikan dengan permintaan baru)
  servoBase.write(90); 
  servoBahu.write(60); 
  servoSiku.write(110); 
  servoCapit.write(5); 

  xTaskCreatePinnedToCore(motorTask, "MotorTask", 2048, NULL, 1, NULL, 1);

  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false); 
  WiFi.softAP(ssid, password);
  
  Serial.println("\n[SUKSES] Access Point Berhasil Dibuat!");
  Serial.print("Nama Wi-Fi : "); Serial.println(ssid);
  Serial.print("Buka IP ini: http://");
  Serial.println(WiFi.softAPIP()); 

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(200, "text/html", htmlPage);
  });

  ws.onEvent(onEvent);
  server.addHandler(&ws);

  server.begin();
  Serial.println("HMI Async Server Berjalan.");
}

void loop() {
  vTaskDelete(NULL);
}