/*
	Copyright 2025 ESP32-C6 VESC Express
	
	MCPWM Web API Implementation
	Web interface for advanced motor control with tuning metrics
*/

#include "vesc_mcpwm_web_api.h"
#include "vesc_mcpwm_motor_control.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include <string.h>
#include <math.h>

static const char* TAG = "MCPWM_WEB_API";

// Global web API state
static httpd_handle_t g_server_handle = NULL;
static mcpwm_web_api_stats_t g_web_stats = {0};
static bool g_telemetry_streaming __attribute__((unused)) = false;
static uint32_t g_telemetry_interval_ms __attribute__((unused)) = 100;

// Note: mcpwm_tuning_profile_t and mcpwm_tuning_config_t are now defined in the header file

// Predefined tuning configurations
static const mcpwm_tuning_config_t g_tuning_profiles[] = {
    {
        .profile = MCPWM_TUNING_TORQUE,
        .name = "Maximum Torque",
        .description = "Optimized for maximum torque and acceleration",
        .current_multiplier = 1.2f,
        .efficiency_weight = 0.3f,
        .thermal_sensitivity = 0.7f,
        .speed_optimization_rpm = 1000.0f,
        .max_current_limit = 60.0f,
        .enable_field_weakening = false,
        .regen_brake_strength = 0.8f
    },
    {
        .profile = MCPWM_TUNING_HIGH_SPEED,
        .name = "High Speed",
        .description = "Optimized for high speed efficiency and performance",
        .current_multiplier = 0.9f,
        .efficiency_weight = 0.7f,
        .thermal_sensitivity = 0.9f,
        .speed_optimization_rpm = 2500.0f,
        .max_current_limit = 40.0f,
        .enable_field_weakening = true,
        .regen_brake_strength = 0.6f
    },
    {
        .profile = MCPWM_TUNING_POWER_ECONOMY,
        .name = "Power Economy",
        .description = "Optimized for maximum range and power efficiency",
        .current_multiplier = 0.7f,
        .efficiency_weight = 0.9f,
        .thermal_sensitivity = 0.5f,
        .speed_optimization_rpm = 1500.0f,
        .max_current_limit = 25.0f,
        .enable_field_weakening = false,
        .regen_brake_strength = 1.0f
    },
    {
        .profile = MCPWM_TUNING_BALANCED,
        .name = "Balanced",
        .description = "Balanced performance across all metrics",
        .current_multiplier = 1.0f,
        .efficiency_weight = 0.6f,
        .thermal_sensitivity = 0.8f,
        .speed_optimization_rpm = 1800.0f,
        .max_current_limit = 45.0f,
        .enable_field_weakening = true,
        .regen_brake_strength = 0.8f
    }
};

// Current active tuning profile
static mcpwm_tuning_profile_t g_active_tuning = MCPWM_TUNING_BALANCED;
static mcpwm_tuning_config_t g_custom_tuning __attribute__((unused)) = {0};

// Internal function declarations
static float mcpwm_apply_tuning_profile(float base_current, const mcpwm_motor_params_t* params);
static const mcpwm_tuning_config_t* mcpwm_get_active_tuning_config(void);
static esp_err_t mcpwm_send_json_response(httpd_req_t *req, const char* json_data);
static esp_err_t mcpwm_send_error_response(httpd_req_t *req, const char* error_msg, int status_code);

bool mcpwm_web_api_init(httpd_handle_t server_handle) {
    if (!server_handle) {
        ESP_LOGE(TAG, "Invalid server handle");
        return false;
    }
    
    g_server_handle = server_handle;
    
    // Register API endpoints
    httpd_uri_t compute_uri = {
        .uri = MCPWM_API_ENDPOINT_COMPUTE,
        .method = HTTP_POST,
        .handler = mcpwm_http_compute_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &compute_uri);
    
    httpd_uri_t status_uri = {
        .uri = MCPWM_API_ENDPOINT_STATUS,
        .method = HTTP_GET,
        .handler = mcpwm_http_status_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &status_uri);
    
    httpd_uri_t config_uri = {
        .uri = MCPWM_API_ENDPOINT_CONFIG,
        .method = HTTP_POST,
        .handler = mcpwm_http_config_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &config_uri);
    
    httpd_uri_t control_uri = {
        .uri = MCPWM_API_ENDPOINT_CONTROL,
        .method = HTTP_POST,
        .handler = mcpwm_http_control_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &control_uri);
    
    httpd_uri_t telemetry_uri = {
        .uri = MCPWM_API_ENDPOINT_TELEMETRY,
        .method = HTTP_GET,
        .handler = mcpwm_http_telemetry_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &telemetry_uri);
    
    // Register web page handlers
    httpd_uri_t main_page_uri = {
        .uri = MCPWM_WEB_PAGE_MAIN,
        .method = HTTP_GET,
        .handler = mcpwm_web_main_page_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &main_page_uri);
    
    httpd_uri_t dashboard_uri = {
        .uri = MCPWM_WEB_PAGE_DASHBOARD,
        .method = HTTP_GET,
        .handler = mcpwm_web_dashboard_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server_handle, &dashboard_uri);
    
    ESP_LOGI(TAG, "MCPWM Web API initialized successfully");
    return true;
}

esp_err_t mcpwm_http_compute_handler(httpd_req_t *req) {
    char buffer[1024];
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    if (ret <= 0) {
        return mcpwm_send_error_response(req, "Failed to receive request data", 400);
    }
    buffer[ret] = '\0';
    
    // Parse request using simple parsing
    mcpwm_web_request_t web_request = {0};
    mcpwm_web_response_t web_response = {0};
    
    // Set default values
    web_request.motor_position = 0.0f;
    web_request.motor_speed_rpm = 0.0f;
    web_request.load_torque = 0.0f;
    web_request.battery_voltage = 48.0f;
    web_request.controller_id = 1;
    web_request.send_to_motor = false;
    
    // Parse request using the helper function
    if (!mcpwm_parse_web_request(buffer, &web_request)) {
        return mcpwm_send_error_response(req, "Invalid request format", 400);
    }
    
    // Set up motor parameters
    mcpwm_motor_params_t motor_params = {
        .motor_position = web_request.motor_position,
        .motor_speed_rpm = web_request.motor_speed_rpm,
        .load_torque = web_request.load_torque,
        .battery_voltage = web_request.battery_voltage > 0 ? web_request.battery_voltage : 48.0f,
        .controller_id = web_request.controller_id > 0 ? web_request.controller_id : 1,
        .enable_optimization = true
    };
    
    // Perform computation with active tuning profile
    uint64_t start_time = esp_timer_get_time();
    
    web_response.result = mcpwm_compute_advanced_control(&motor_params, MCPWM_COMPUTATION_FOC_ADVANCED);
    
    // Apply tuning profile adjustments
    web_response.result.optimized_current = mcpwm_apply_tuning_profile(web_response.result.optimized_current, &motor_params);
    
    uint64_t end_time = esp_timer_get_time();
    web_response.result.computation_time_us = (uint32_t)(end_time - start_time);
    
    // Send to motor if requested
    if (web_request.send_to_motor && web_response.result.computation_valid) {
        web_response.command_sent = mcpwm_send_computed_current(motor_params.controller_id, web_response.result.optimized_current);
        if (web_response.command_sent) {
            snprintf(web_response.status_message, sizeof(web_response.status_message), 
                    "Computed current %.2fA sent to controller %d", 
                    web_response.result.optimized_current, motor_params.controller_id);
        } else {
            snprintf(web_response.status_message, sizeof(web_response.status_message), 
                    "Failed to send command to controller %d", motor_params.controller_id);
        }
    } else {
        snprintf(web_response.status_message, sizeof(web_response.status_message), 
                "Computation completed successfully");
    }
    
    // Generate JSON response
    char response_buffer[2048];
    const mcpwm_tuning_config_t* active_config = mcpwm_get_active_tuning_config();
    
    snprintf(response_buffer, sizeof(response_buffer),
        "{"
        "\"success\":true,"
        "\"computation_result\":{"
            "\"optimized_current\":%.2f,"
            "\"optimized_duty\":%.3f,"
            "\"efficiency_prediction\":%.1f,"
            "\"thermal_derating\":%.2f,"
            "\"computation_time_us\":%lu,"
            "\"computation_valid\":%s"
        "},"
        "\"tuning_profile\":{"
            "\"name\":\"%s\","
            "\"description\":\"%s\","
            "\"current_multiplier\":%.2f,"
            "\"efficiency_weight\":%.2f"
        "},"
        "\"command_sent\":%s,"
        "\"status_message\":\"%s\""
        "}",
        web_response.result.optimized_current,
        web_response.result.optimized_duty,
        web_response.result.efficiency_prediction,
        web_response.result.thermal_derating,
        web_response.result.computation_time_us,
        web_response.result.computation_valid ? "true" : "false",
        active_config->name,
        active_config->description,
        active_config->current_multiplier,
        active_config->efficiency_weight,
        web_response.command_sent ? "true" : "false",
        web_response.status_message
    );
    
    mcpwm_update_web_api_stats(web_response.result.computation_time_us / 1000, true);
    
    return mcpwm_send_json_response(req, response_buffer);
}

esp_err_t mcpwm_http_status_handler(httpd_req_t *req) {
    char response_buffer[1024];
    mcpwm_system_state_t* system_state = mcpwm_get_system_state();
    mcpwm_performance_stats_t* perf_stats = mcpwm_get_performance_stats();
    const mcpwm_tuning_config_t* active_config = mcpwm_get_active_tuning_config();
    
    snprintf(response_buffer, sizeof(response_buffer),
        "{"
        "\"success\":true,"
        "\"mcpwm_status\":{"
            "\"initialized\":%s,"
            "\"computation_enabled\":%s,"
            "\"total_computations\":%lu,"
            "\"successful_computations\":%lu,"
            "\"avg_computation_time_us\":%.1f"
        "},"
        "\"performance_stats\":{"
            "\"computation_count\":%lu,"
            "\"avg_time_us\":%.1f,"
            "\"min_time_us\":%lu,"
            "\"max_time_us\":%lu"
        "},"
        "\"active_tuning\":{"
            "\"name\":\"%s\","
            "\"description\":\"%s\","
            "\"current_multiplier\":%.2f,"
            "\"efficiency_weight\":%.2f,"
            "\"max_current_limit\":%.1f"
        "},"
        "\"web_api_stats\":{"
            "\"total_requests\":%lu,"
            "\"successful_requests\":%lu,"
            "\"failed_requests\":%lu"
        "}"
        "}",
        system_state->mcpwm_initialized ? "true" : "false",
        system_state->computation_enabled ? "true" : "false",
        system_state->total_computations,
        system_state->successful_computations,
        system_state->avg_computation_time_us,
        perf_stats->computation_count,
        perf_stats->avg_time_us,
        perf_stats->min_time_us,
        perf_stats->max_time_us,
        active_config->name,
        active_config->description,
        active_config->current_multiplier,
        active_config->efficiency_weight,
        active_config->max_current_limit,
        g_web_stats.total_requests,
        g_web_stats.successful_requests,
        g_web_stats.failed_requests
    );
    
    return mcpwm_send_json_response(req, response_buffer);
}

esp_err_t mcpwm_http_config_handler(httpd_req_t *req) {
    char buffer[512];
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    if (ret <= 0) {
        return mcpwm_send_error_response(req, "Failed to receive request data", 400);
    }
    buffer[ret] = '\0';
    
    // Simple configuration parsing without JSON library
    // Handle tuning profile change
    if (strstr(buffer, "\"tuning_profile\"")) {
        if (strstr(buffer, "\"torque\"")) {
            g_active_tuning = MCPWM_TUNING_TORQUE;
            ESP_LOGI(TAG, "Tuning profile changed to: torque");
        } else if (strstr(buffer, "\"high_speed\"")) {
            g_active_tuning = MCPWM_TUNING_HIGH_SPEED;
            ESP_LOGI(TAG, "Tuning profile changed to: high_speed");
        } else if (strstr(buffer, "\"power_economy\"")) {
            g_active_tuning = MCPWM_TUNING_POWER_ECONOMY;
            ESP_LOGI(TAG, "Tuning profile changed to: power_economy");
        } else if (strstr(buffer, "\"balanced\"")) {
            g_active_tuning = MCPWM_TUNING_BALANCED;
            ESP_LOGI(TAG, "Tuning profile changed to: balanced");
        }
    }
    
    // Handle computation enable/disable
    if (strstr(buffer, "\"enable_computation\"")) {
        bool enable = (strstr(buffer, "true") != NULL);
        mcpwm_motor_control_enable(enable);
        ESP_LOGI(TAG, "MCPWM computation %s", enable ? "enabled" : "disabled");
    }
    
    char response_buffer[256];
    snprintf(response_buffer, sizeof(response_buffer),
        "{"
        "\"success\":true,"
        "\"message\":\"Configuration updated successfully\","
        "\"active_tuning\":\"%s\""
        "}",
        g_tuning_profiles[g_active_tuning].name
    );
    
    return mcpwm_send_json_response(req, response_buffer);
}

esp_err_t mcpwm_http_control_handler(httpd_req_t *req) {
    char buffer[512];
    int ret = httpd_req_recv(req, buffer, sizeof(buffer) - 1);
    if (ret <= 0) {
        return mcpwm_send_error_response(req, "Failed to receive request data", 400);
    }
    buffer[ret] = '\0';
    
    // Simple control command parsing without JSON library
    char response_buffer[256];
    bool success = false;
    
    // Handle start/stop commands
    if (strstr(buffer, "\"command\":\"start\"")) {
        mcpwm_start_realtime_computation(100); // 100ms default interval
        snprintf(response_buffer, sizeof(response_buffer), 
            "{\"success\":true,\"message\":\"MCPWM computation started\"}");
        success = true;
    } else if (strstr(buffer, "\"command\":\"stop\"")) {
        mcpwm_stop_realtime_computation();
        snprintf(response_buffer, sizeof(response_buffer), 
            "{\"success\":true,\"message\":\"MCPWM computation stopped\"}");
        success = true;
    } else if (strstr(buffer, "\"command\":\"reset\"")) {
        // Reset performance stats by reinitializing system
        mcpwm_system_state_t* state = mcpwm_get_system_state();
        if (state) {
            state->total_computations = 0;
            state->successful_computations = 0;
        }
        snprintf(response_buffer, sizeof(response_buffer), 
            "{\"success\":true,\"message\":\"Performance statistics reset\"}");
        success = true;
    } else {
        snprintf(response_buffer, sizeof(response_buffer), 
            "{\"success\":false,\"message\":\"Unknown control command\"}");
    }
    
    return mcpwm_send_json_response(req, response_buffer);
}

esp_err_t mcpwm_http_telemetry_handler(httpd_req_t *req) {
    mcpwm_web_telemetry_t telemetry;
    mcpwm_collect_web_telemetry(&telemetry);
    
    char response_buffer[1024];
    mcpwm_serialize_telemetry(&telemetry, response_buffer, sizeof(response_buffer));
    
    return mcpwm_send_json_response(req, response_buffer);
}

// Tuning profile application
static float mcpwm_apply_tuning_profile(float base_current, const mcpwm_motor_params_t* params) {
    const mcpwm_tuning_config_t* config = mcpwm_get_active_tuning_config();
    
    float tuned_current = base_current * config->current_multiplier;
    
    // Apply profile-specific optimizations
    switch (g_active_tuning) {
        case MCPWM_TUNING_TORQUE:
            // Maximize torque - higher current at low speeds
            if (params->motor_speed_rpm < 1500.0f) {
                tuned_current *= 1.1f; // 10% boost for low-speed torque
            }
            break;
            
        case MCPWM_TUNING_HIGH_SPEED:
            // Optimize for high speed efficiency
            if (params->motor_speed_rpm > 2000.0f) {
                tuned_current *= 0.95f; // Slight reduction for high-speed efficiency
                // Apply field weakening simulation
                float speed_factor = params->motor_speed_rpm / 3000.0f;
                tuned_current *= (1.0f + speed_factor * 0.2f);
            }
            break;
            
        case MCPWM_TUNING_POWER_ECONOMY:
            // Maximize efficiency and range
            float efficiency_factor = 1.0f;
            if (params->battery_voltage > 0) {
                // Optimize for battery voltage
                efficiency_factor = fminf(params->battery_voltage / 48.0f, 1.2f);
            }
            tuned_current *= efficiency_factor * 0.85f; // Reduce current for efficiency
            break;
            
        case MCPWM_TUNING_BALANCED:
        default:
            // Balanced approach - no additional modifications
            break;
    }
    
    // Apply current limits based on profile
    tuned_current = fminf(tuned_current, config->max_current_limit);
    tuned_current = fmaxf(tuned_current, -config->max_current_limit);
    
    return tuned_current;
}

static const mcpwm_tuning_config_t* mcpwm_get_active_tuning_config(void) {
    if (g_active_tuning < sizeof(g_tuning_profiles) / sizeof(g_tuning_profiles[0])) {
        return &g_tuning_profiles[g_active_tuning];
    }
    return &g_tuning_profiles[MCPWM_TUNING_BALANCED]; // Fallback
}

// Utility functions
static esp_err_t mcpwm_send_json_response(httpd_req_t *req, const char* json_data) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, json_data, strlen(json_data));
}

static esp_err_t mcpwm_send_error_response(httpd_req_t *req, const char* error_msg, int status_code) {
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "application/json");
    
    char error_buffer[256];
    snprintf(error_buffer, sizeof(error_buffer),
        "{\"success\":false,\"error\":\"%s\"}", error_msg);
    
    g_web_stats.failed_requests++;
    return httpd_resp_send(req, error_buffer, strlen(error_buffer));
}

void mcpwm_collect_web_telemetry(mcpwm_web_telemetry_t* telemetry) {
    if (!telemetry) return;
    
    mcpwm_system_state_t* system_state = mcpwm_get_system_state();
    mcpwm_performance_stats_t* perf_stats = mcpwm_get_performance_stats();
    
    telemetry->timestamp_ms = esp_timer_get_time() / 1000;
    telemetry->computed_current = 0.0f; // Would be last computed value
    telemetry->computed_duty = 0.0f;    // Would be last computed value
    telemetry->efficiency_prediction = 85.0f; // Placeholder
    telemetry->thermal_derating = 1.0f;
    telemetry->computation_time_us = perf_stats->avg_time_us;
    telemetry->total_computations = system_state->total_computations;
    telemetry->cpu_usage_percent = system_state->cpu_usage_percent;
    telemetry->computation_active = system_state->computation_enabled;
}

size_t mcpwm_serialize_telemetry(const mcpwm_web_telemetry_t* telemetry, char* buffer, size_t buffer_size) {
    if (!telemetry || !buffer) return 0;
    
    const mcpwm_tuning_config_t* active_config = mcpwm_get_active_tuning_config();
    
    return snprintf(buffer, buffer_size,
        "{"
        "\"success\":true,"
        "\"timestamp_ms\":%lu,"
        "\"telemetry\":{"
            "\"computed_current\":%.2f,"
            "\"computed_duty\":%.3f,"
            "\"efficiency_prediction\":%.1f,"
            "\"thermal_derating\":%.2f,"
            "\"computation_time_us\":%lu,"
            "\"total_computations\":%lu,"
            "\"cpu_usage_percent\":%.1f,"
            "\"computation_active\":%s"
        "},"
        "\"active_tuning\":{"
            "\"name\":\"%s\","
            "\"current_multiplier\":%.2f,"
            "\"max_current_limit\":%.1f"
        "}"
        "}",
        telemetry->timestamp_ms,
        telemetry->computed_current,
        telemetry->computed_duty,
        telemetry->efficiency_prediction,
        telemetry->thermal_derating,
        telemetry->computation_time_us,
        telemetry->total_computations,
        telemetry->cpu_usage_percent,
        telemetry->computation_active ? "true" : "false",
        active_config->name,
        active_config->current_multiplier,
        active_config->max_current_limit
    );
}

void mcpwm_update_web_api_stats(uint32_t response_time_ms, bool success) {
    g_web_stats.total_requests++;
    if (success) {
        g_web_stats.successful_requests++;
    } else {
        g_web_stats.failed_requests++;
    }
    
    // Update average response time
    static uint32_t total_response_time = 0;
    total_response_time += response_time_ms;
    g_web_stats.avg_response_time_ms = total_response_time / g_web_stats.total_requests;
}

mcpwm_web_api_stats_t* mcpwm_get_web_api_stats(void) {
    return &g_web_stats;
}

// Web page handlers (returning simple HTML for now)
esp_err_t mcpwm_web_main_page_handler(httpd_req_t *req) {
    const char* html_page = mcpwm_generate_main_page_html();
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, html_page, strlen(html_page));
}

esp_err_t mcpwm_web_dashboard_handler(httpd_req_t *req) {
    const char* html_page = mcpwm_generate_dashboard_html();
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, html_page, strlen(html_page));
}

// HTML generation functions (basic implementation)
const char* mcpwm_generate_main_page_html(void) {
    static const char* html = 
        "<!DOCTYPE html>"
        "<html><head><title>MCPWM Motor Control</title>"
        "<style>"
        "body { font-family: Arial, sans-serif; margin: 20px; }"
        ".profile-btn { padding: 10px 20px; margin: 5px; background: #007bff; color: white; border: none; border-radius: 5px; cursor: pointer; }"
        ".profile-btn.active { background: #28a745; }"
        ".control-panel { border: 1px solid #ddd; padding: 20px; margin: 10px 0; border-radius: 5px; }"
        ".result { background: #f8f9fa; padding: 15px; border-radius: 5px; margin: 10px 0; }"
        "</style></head>"
        "<body>"
        "<h1>MCPWM Advanced Motor Control</h1>"
        "<div class='control-panel'>"
        "<h2>Tuning Profiles</h2>"
        "<button class='profile-btn' onclick='setProfile(\"torque\")'>Maximum Torque</button>"
        "<button class='profile-btn' onclick='setProfile(\"high_speed\")'>High Speed</button>"
        "<button class='profile-btn' onclick='setProfile(\"power_economy\")'>Power Economy</button>"
        "<button class='profile-btn' onclick='setProfile(\"balanced\")'>Balanced</button>"
        "</div>"
        "<div class='control-panel'>"
        "<h2>Motor Parameters</h2>"
        "<label>Motor Position (degrees): <input type='number' id='motor_position' value='0' step='0.1'></label><br><br>"
        "<label>Motor Speed (RPM): <input type='number' id='motor_speed' value='1500' step='10'></label><br><br>"
        "<label>Load Torque (Nm): <input type='number' id='load_torque' value='5' step='0.1'></label><br><br>"
        "<label>Battery Voltage (V): <input type='number' id='battery_voltage' value='48' step='0.1'></label><br><br>"
        "<label>Controller ID: <input type='number' id='controller_id' value='1' min='1' max='255'></label><br><br>"
        "<label><input type='checkbox' id='send_to_motor'> Send to Motor</label><br><br>"
        "<button onclick='computeMotorControl()' style='padding: 10px 30px; background: #28a745; color: white; border: none; border-radius: 5px;'>Compute Motor Control</button>"
        "</div>"
        "<div id='result' class='result' style='display:none;'></div>"
        "<script>"
        "let activeProfile = 'balanced';"
        "function setProfile(profile) {"
        "  activeProfile = profile;"
        "  document.querySelectorAll('.profile-btn').forEach(btn => btn.classList.remove('active'));"
        "  event.target.classList.add('active');"
        "}"
        "function computeMotorControl() {"
        "  const data = {"
        "    motor_position: parseFloat(document.getElementById('motor_position').value),"
        "    motor_speed_rpm: parseFloat(document.getElementById('motor_speed').value),"
        "    load_torque: parseFloat(document.getElementById('load_torque').value),"
        "    battery_voltage: parseFloat(document.getElementById('battery_voltage').value),"
        "    controller_id: parseInt(document.getElementById('controller_id').value),"
        "    tuning_profile: activeProfile,"
        "    send_to_motor: document.getElementById('send_to_motor').checked"
        "  };"
        "  fetch('/api/mcpwm/compute', {"
        "    method: 'POST',"
        "    headers: {'Content-Type': 'application/json'},"
        "    body: JSON.stringify(data)"
        "  })"
        "  .then(response => response.json())"
        "  .then(result => {"
        "    const resultDiv = document.getElementById('result');"
        "    if (result.success) {"
        "      resultDiv.innerHTML = '<h3>Computation Result</h3>' +"
        "        '<p><strong>Optimized Current:</strong> ' + result.computation_result.optimized_current + ' A</p>' +"
        "        '<p><strong>Optimized Duty:</strong> ' + result.computation_result.optimized_duty + '</p>' +"
        "        '<p><strong>Efficiency Prediction:</strong> ' + result.computation_result.efficiency_prediction + '%</p>' +"
        "        '<p><strong>Computation Time:</strong> ' + result.computation_result.computation_time_us + ' μs</p>' +"
        "        '<p><strong>Tuning Profile:</strong> ' + result.tuning_profile.name + '</p>' +"
        "        '<p><strong>Status:</strong> ' + result.status_message + '</p>';"
        "    } else {"
        "      resultDiv.innerHTML = '<h3>Error</h3><p>' + result.error + '</p>';"
        "    }"
        "    resultDiv.style.display = 'block';"
        "  })"
        "  .catch(error => {"
        "    document.getElementById('result').innerHTML = '<h3>Error</h3><p>' + error + '</p>';"
        "    document.getElementById('result').style.display = 'block';"
        "  });"
        "}"
        "</script>"
        "</body></html>";
    
    return html;
}

const char* mcpwm_generate_dashboard_html(void) {
    static const char* html = 
        "<!DOCTYPE html>"
        "<html><head><title>MCPWM Dashboard</title>"
        "<style>"
        "body { font-family: Arial, sans-serif; margin: 20px; }"
        ".dashboard { display: grid; grid-template-columns: 1fr 1fr; gap: 20px; }"
        ".card { border: 1px solid #ddd; padding: 20px; border-radius: 5px; background: #f8f9fa; }"
        ".metric { font-size: 24px; font-weight: bold; color: #007bff; }"
        "</style></head>"
        "<body>"
        "<h1>MCPWM System Dashboard</h1>"
        "<div class='dashboard'>"
        "<div class='card'>"
        "<h3>System Status</h3>"
        "<div id='system-status'>Loading...</div>"
        "</div>"
        "<div class='card'>"
        "<h3>Performance Stats</h3>"
        "<div id='performance-stats'>Loading...</div>"
        "</div>"
        "<div class='card'>"
        "<h3>Active Tuning Profile</h3>"
        "<div id='tuning-profile'>Loading...</div>"
        "</div>"
        "<div class='card'>"
        "<h3>Real-time Telemetry</h3>"
        "<div id='telemetry'>Loading...</div>"
        "</div>"
        "</div>"
        "<script>"
        "function updateDashboard() {"
        "  fetch('/api/mcpwm/status')"
        "  .then(response => response.json())"
        "  .then(data => {"
        "    if (data.success) {"
        "      document.getElementById('system-status').innerHTML = "
        "        '<p>Initialized: ' + (data.mcpwm_status.initialized ? 'Yes' : 'No') + '</p>' +"
        "        '<p>Computation Enabled: ' + (data.mcpwm_status.computation_enabled ? 'Yes' : 'No') + '</p>' +"
        "        '<p>Total Computations: <span class=\"metric\">' + data.mcpwm_status.total_computations + '</span></p>';"
        "      document.getElementById('performance-stats').innerHTML = "
        "        '<p>Avg Time: <span class=\"metric\">' + data.performance_stats.avg_time_us.toFixed(1) + '</span> μs</p>' +"
        "        '<p>Min Time: ' + data.performance_stats.min_time_us + ' μs</p>' +"
        "        '<p>Max Time: ' + data.performance_stats.max_time_us + ' μs</p>';"
        "      document.getElementById('tuning-profile').innerHTML = "
        "        '<p>Name: <span class=\"metric\">' + data.active_tuning.name + '</span></p>' +"
        "        '<p>Description: ' + data.active_tuning.description + '</p>' +"
        "        '<p>Current Multiplier: ' + data.active_tuning.current_multiplier + '</p>';"
        "    }"
        "  });"
        "  fetch('/api/mcpwm/telemetry')"
        "  .then(response => response.json())"
        "  .then(data => {"
        "    if (data.success) {"
        "      document.getElementById('telemetry').innerHTML = "
        "        '<p>Computation Time: <span class=\"metric\">' + data.telemetry.computation_time_us.toFixed(1) + '</span> μs</p>' +"
        "        '<p>CPU Usage: ' + data.telemetry.cpu_usage_percent.toFixed(1) + '%</p>' +"
        "        '<p>Active: ' + (data.telemetry.computation_active ? 'Yes' : 'No') + '</p>';"
        "    }"
        "  });"
        "}"
        "setInterval(updateDashboard, 1000);"
        "updateDashboard();"
        "</script>"
        "</body></html>";
    
    return html;
}

// Missing function implementations
bool mcpwm_parse_web_request(const char* json_data, mcpwm_web_request_t* request) {
    if (!json_data || !request) return false;
    
    // Simple manual JSON parsing for key fields
    // In a production system, you'd use a proper JSON parser
    char* pos;
    
    // Parse motor_position
    pos = strstr(json_data, "\"motor_position\":");
    if (pos) {
        request->motor_position = strtof(pos + 17, NULL);
    }
    
    // Parse motor_speed_rpm
    pos = strstr(json_data, "\"motor_speed_rpm\":");
    if (pos) {
        request->motor_speed_rpm = strtof(pos + 18, NULL);
    }
    
    // Parse load_torque
    pos = strstr(json_data, "\"load_torque\":");
    if (pos) {
        request->load_torque = strtof(pos + 14, NULL);
    }
    
    // Parse controller_id
    pos = strstr(json_data, "\"controller_id\":");
    if (pos) {
        request->controller_id = (uint8_t)atoi(pos + 16);
    }
    
    // Parse send_to_motor
    pos = strstr(json_data, "\"send_to_motor\":");
    if (pos) {
        request->send_to_motor = (strstr(pos + 16, "true") != NULL);
    }
    
    return true;
}

bool mcpwm_validate_web_request(const mcpwm_web_request_t* request) {
    if (!request) return false;
    
    // Validate motor position (0-360 degrees)
    if (request->motor_position < 0.0f || request->motor_position > 360.0f) {
        return false;
    }
    
    // Validate motor speed (reasonable range)
    if (fabsf(request->motor_speed_rpm) > 10000.0f) {
        return false;
    }
    
    // Validate load torque (reasonable range)
    if (fabsf(request->load_torque) > 100.0f) {
        return false;
    }
    
    // Validate controller ID
    if (request->controller_id > MCPWM_MAX_CONTROLLERS) {
        return false;
    }
    
    return true;
}

size_t mcpwm_serialize_web_response(const mcpwm_web_response_t* response, char* buffer, size_t buffer_size) {
    if (!response || !buffer) return 0;
    
    return snprintf(buffer, buffer_size,
        "{"
        "\"success\":%s,"
        "\"request_id\":%lu,"
        "\"command_sent\":%s,"
        "\"computation_result\":{"
            "\"optimized_current\":%.2f,"
            "\"optimized_duty\":%.3f,"
            "\"efficiency_prediction\":%.1f,"
            "\"computation_time_us\":%lu"
        "},"
        "\"status_message\":\"%s\""
        "}",
        response->result.computation_valid ? "true" : "false",
        response->request_id,
        response->command_sent ? "true" : "false",
        response->result.optimized_current,
        response->result.optimized_duty,
        response->result.efficiency_prediction,
        response->result.computation_time_us,
        response->status_message
    );
}

