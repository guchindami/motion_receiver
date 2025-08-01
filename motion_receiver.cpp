#include <bcm2835.h>
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <string.h>
#include <stdlib.h>

// RFM95 register definitions
#define RH_RF95_REG_00_FIFO                                0x00
#define RH_RF95_REG_01_OP_MODE                             0x01
#define RH_RF95_REG_06_FRF_MSB                             0x06
#define RH_RF95_REG_07_FRF_MID                             0x07
#define RH_RF95_REG_08_FRF_LSB                             0x08
#define RH_RF95_REG_0D_FIFO_ADDR_PTR                       0x0d
#define RH_RF95_REG_0E_FIFO_TX_BASE_ADDR                   0x0e
#define RH_RF95_REG_0F_FIFO_RX_BASE_ADDR                   0x0f
#define RH_RF95_REG_10_FIFO_RX_CURRENT_ADDR                0x10
#define RH_RF95_REG_12_IRQ_FLAGS                           0x12
#define RH_RF95_REG_13_RX_NB_BYTES                         0x13
#define RH_RF95_REG_1A_PKT_RSSI_VALUE                      0x1a
#define RH_RF95_REG_1D_MODEM_CONFIG1                       0x1d
#define RH_RF95_REG_1E_MODEM_CONFIG2                       0x1e
#define RH_RF95_REG_26_MODEM_CONFIG3                       0x26

// Pin definitions
#define RF_CS_PIN   25   // GPIO 25 (Pin 22)
#define RF_IRQ_PIN  24   // GPIO 24 (Pin 18)  
#define RF_RST_PIN  22   // GPIO 22 (Pin 15)

// Frequency for ESP32 communication (915.0 MHz)
#define RF_FREQUENCY 915000000

volatile sig_atomic_t force_exit = false;

void sig_handler(int sig) {
    printf("\nShutting down motion receiver...\n");
    force_exit = true;
}

uint8_t spi_read(uint8_t reg) {
    bcm2835_gpio_write(RF_CS_PIN, LOW);
    bcm2835_spi_transfer(reg & ~0x80);
    uint8_t val = bcm2835_spi_transfer(0);
    bcm2835_gpio_write(RF_CS_PIN, HIGH);
    return val;
}

void spi_write(uint8_t reg, uint8_t val) {
    bcm2835_gpio_write(RF_CS_PIN, LOW);
    bcm2835_spi_transfer(reg | 0x80);
    bcm2835_spi_transfer(val);
    bcm2835_gpio_write(RF_CS_PIN, HIGH);
}

void send_notification(const char* message) {
    // Get current time
    time_t now = time(0);
    char* timestr = ctime(&now);
    timestr[strlen(timestr)-1] = '\0'; // Remove newline
    
    // Log to console
    printf("[%s] MOTION DETECTED: %s\n", timestr, message);
    
    // Send desktop notification (if GUI available)
    char notify_cmd[256];
    snprintf(notify_cmd, sizeof(notify_cmd), 
             "DISPLAY=:0 notify-send 'Motion Alert' '%s detected at %s' --icon=dialog-warning --urgency=critical", 
             message, timestr);
    system(notify_cmd);
    
    // Speak notification (optional)
    char speak_cmd[256];
    snprintf(speak_cmd, sizeof(speak_cmd), "espeak 'Motion detected' 2>/dev/null &");
    system(speak_cmd);
    
    // Log to file
    FILE *logfile = fopen("/home/pi/motion_log.txt", "a");
    if (logfile) {
        fprintf(logfile, "[%s] Motion detected: %s\n", timestr, message);
        fclose(logfile);
    }
}

bool rfm95_init() {
    // Reset the module
    bcm2835_gpio_write(RF_RST_PIN, LOW);
    bcm2835_delay(10);
    bcm2835_gpio_write(RF_RST_PIN, HIGH);
    bcm2835_delay(10);
    
    // Check version
    uint8_t version = spi_read(0x42);
    if (version != 0x12) {
        printf("RFM95 not found. Version: 0x%02x\n", version);
        return false;
    }
    
    // Set to sleep mode
    spi_write(RH_RF95_REG_01_OP_MODE, 0x00);
    
    // Set to LoRa mode
    spi_write(RH_RF95_REG_01_OP_MODE, 0x80);
    
    // Set frequency (915.0 MHz to match ESP32)
    uint64_t frf = ((uint64_t)RF_FREQUENCY << 19) / 32000000;
    spi_write(RH_RF95_REG_06_FRF_MSB, (frf >> 16) & 0xff);
    spi_write(RH_RF95_REG_07_FRF_MID, (frf >> 8) & 0xff);
    spi_write(RH_RF95_REG_08_FRF_LSB, frf & 0xff);
    
    // Set modem config to match RadioHead defaults
    // BW=125kHz, CR=4/5, SF=7 (same as ESP32 RadioHead library)
    spi_write(RH_RF95_REG_1D_MODEM_CONFIG1, 0x72);
    spi_write(RH_RF95_REG_1E_MODEM_CONFIG2, 0x74);
    spi_write(RH_RF95_REG_26_MODEM_CONFIG3, 0x04);
    
    // Set FIFO base addresses
    spi_write(RH_RF95_REG_0E_FIFO_TX_BASE_ADDR, 0x00);
    spi_write(RH_RF95_REG_0F_FIFO_RX_BASE_ADDR, 0x00);
    
    // Set to receive mode
    spi_write(RH_RF95_REG_01_OP_MODE, 0x85);
    
    printf("RFM95 initialized successfully on 915.0 MHz!\n");
    return true;
}

int main() {
    signal(SIGINT, sig_handler);
    
    printf("=== LoRa Motion Detection Receiver ===\n");
    printf("Listening for ESP32 motion alerts on 915.0 MHz\n");
    
    if (!bcm2835_init()) {
        printf("bcm2835_init failed\n");
        return 1;
    }
    
    // Setup SPI
    if (!bcm2835_spi_begin()) {
        printf("bcm2835_spi_begin failed\n");
        return 1;
    }
    
    bcm2835_spi_setBitOrder(BCM2835_SPI_BIT_ORDER_MSBFIRST);
    bcm2835_spi_setDataMode(BCM2835_SPI_MODE0);
    bcm2835_spi_setClockDivider(BCM2835_SPI_CLOCK_DIVIDER_256);
    
    // Setup GPIO pins
    bcm2835_gpio_fsel(RF_CS_PIN, BCM2835_GPIO_FSEL_OUTP);
    bcm2835_gpio_fsel(RF_RST_PIN, BCM2835_GPIO_FSEL_OUTP);
    bcm2835_gpio_fsel(RF_IRQ_PIN, BCM2835_GPIO_FSEL_INPT);
    
    bcm2835_gpio_write(RF_CS_PIN, HIGH);
    bcm2835_gpio_write(RF_RST_PIN, HIGH);
    
    if (!rfm95_init()) {
        printf("RFM95 initialization failed\n");
        bcm2835_spi_end();
        bcm2835_close();
        return 1;
    }
    
    printf("Ready to receive motion alerts...\n");
    printf("Motion log will be saved to: /home/pi/motion_log.txt\n");
    printf("Press Ctrl+C to exit\n\n");
    
    while (!force_exit) {
        // Check for received packets
        uint8_t irq_flags = spi_read(RH_RF95_REG_12_IRQ_FLAGS);
        
        if (irq_flags & 0x40) { // RxDone
            uint8_t nb_bytes = spi_read(RH_RF95_REG_13_RX_NB_BYTES);
            uint8_t fifo_addr = spi_read(RH_RF95_REG_10_FIFO_RX_CURRENT_ADDR);
            
            // Set FIFO address pointer
            spi_write(RH_RF95_REG_0D_FIFO_ADDR_PTR, fifo_addr);
            
            // Read packet
            uint8_t packet[256];
            bcm2835_gpio_write(RF_CS_PIN, LOW);
            bcm2835_spi_transfer(RH_RF95_REG_00_FIFO & ~0x80);
            for (int i = 0; i < nb_bytes; i++) {
                packet[i] = bcm2835_spi_transfer(0);
            }
            bcm2835_gpio_write(RF_CS_PIN, HIGH);
            
            // Null terminate the packet
            packet[nb_bytes] = '\0';
            
            // Get RSSI
            int16_t rssi = spi_read(RH_RF95_REG_1A_PKT_RSSI_VALUE) - 137;
            
            // Check if this is a motion detection message
            if (strncmp((char*)packet, "motion=1", 8) == 0) {
                char full_message[128];
                snprintf(full_message, sizeof(full_message), 
                         "Motion sensor triggered (RSSI: %d dBm)", rssi);
                send_notification(full_message);
            } else {
                // Log other messages
                printf("Received: %s (RSSI: %d dBm)\n", (char*)packet, rssi);
            }
            
            // Clear IRQ flags
            spi_write(RH_RF95_REG_12_IRQ_FLAGS, 0xff);
            
            // Reset to receive mode
            spi_write(RH_RF95_REG_01_OP_MODE, 0x85);
        }
        
        bcm2835_delay(50);
    }
    
    printf("Shutting down...\n");
    bcm2835_spi_end();
    bcm2835_close();
    return 0;
}