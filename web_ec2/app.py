from flask import Flask, request, jsonify, render_template
from datetime import datetime

app = Flask(__name__)

# Latest live reading
last_data = {
    "timestamp": None,
    "temperature": None,
    "humidity": None,
    "ldr_raw": None,
    "light": None,     # "dark" or "bright"
    "servo": None,     # angle
    "led": None,       # 0 or 1
    "buzzer": None     # 0 or 1
}

# History for charts
history = []
MAX_HISTORY = 200

# Buzzer event log (only log when it turns ON)
buzzer_events = []
MAX_BUZZER_EVENTS = 200
last_buzzer_state = 0  # 0 = off, 1 = on


@app.route("/data", methods=["POST"])
def handle_data():
    global last_data, history, buzzer_events, last_buzzer_state

    if not request.is_json:
        return jsonify({"error": "Expected JSON body"}), 400

    data = request.get_json()

    timestamp = datetime.utcnow().isoformat() + "Z"

    # Extract new reading
    new_buzzer = data.get("buzzer", 0)
    try:
        new_buzzer = int(new_buzzer)
    except (TypeError, ValueError):
        new_buzzer = 0

    last_data = {
        "timestamp": timestamp,
        "temperature": data.get("temperature"),
        "humidity": data.get("humidity"),
        "ldr_raw": data.get("ldr_raw"),
        "light": data.get("light"),
        "servo": data.get("servo"),
        "led": data.get("led"),
        "buzzer": new_buzzer,
    }

    # Store in history for charts
    history.append(last_data.copy())
    if len(history) > MAX_HISTORY:
        history = history[-MAX_HISTORY:]

    # ?? If buzzer just turned ON (0 -> 1), record an event
    if last_buzzer_state == 0 and new_buzzer == 1:
        event = {
            "timestamp": timestamp,
            "temperature": last_data["temperature"],
            "humidity": last_data["humidity"],
            "ldr_raw": last_data["ldr_raw"],
            "light": last_data["light"],
            "servo": last_data["servo"],
            "led": last_data["led"],
            "buzzer": last_data["buzzer"],
        }
        buzzer_events.append(event)
        if len(buzzer_events) > MAX_BUZZER_EVENTS:
            buzzer_events[:] = buzzer_events[-MAX_BUZZER_EVENTS:]
        print("[BUZZER EVENT] Logged:", event)

    # Update last buzzer state for next time
    last_buzzer_state = new_buzzer

    print("[/data] Received:", last_data)
    return jsonify({"status": "ok", "timestamp": timestamp})


@app.route("/api/latest", methods=["GET"])
def api_latest():
    return jsonify(last_data)


@app.route("/api/history", methods=["GET"])
def api_history():
    return jsonify(history)


@app.route("/api/buzzer_events", methods=["GET"])
def api_buzzer_events():
    """Return all buzzer events (list of conditions when buzzer rang)."""
    return jsonify(buzzer_events)


@app.route("/", methods=["GET"])
def dashboard():
    return render_template("dashboard.html")


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=True)
