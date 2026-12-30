import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

const NAME = 'com.aava9.Kvikk';
const PATH = '/Apps';

// Only talks to Kvikk, and only while it runs.
export default class Kvikk extends Extension {
    enable() {
        this._watch = Gio.bus_watch_name(Gio.BusType.SESSION, NAME, Gio.BusNameWatcherFlags.NONE,
            (bus, name, owner) => this._start(bus, owner), () => this._stop());
    }

    disable() {
        Gio.bus_unwatch_name(this._watch);
        this._watch = 0;
        this._stop();
    }

    _start(bus, owner) {
        this._stop();
        this._bus = bus;
        this._owner = owner;
        this._asked = bus.signal_subscribe(owner, NAME, 'Asked', PATH, null, Gio.DBusSignalFlags.NONE,
            (_bus, _sender, _path, _interface, _signal, what) => this._answer(what.deepUnpack()[0]));
        this._focus = global.display.connect('notify::focus-window', () => this._front());
        this._front();
    }

    _stop() {
        if (this._asked)
            this._bus.signal_unsubscribe(this._asked);
        if (this._focus)
            global.display.disconnect(this._focus);
        this._unwatchWindow();
        this._asked = this._focus = 0;
        this._bus = this._owner = null;
    }

    _unwatchWindow() {
        if (this._class)
            this._window.disconnect(this._class);
        this._class = 0;
        this._window = null;
    }

    _front() {
        this._unwatchWindow();
        this._window = global.display.focus_window;
        // Some apps set their class after the window opens.
        if (this._window)
            this._class = this._window.connect('notify::wm-class', () => this._send('Front', '(s)', [this._window.wm_class ?? '']));
        this._send('Front', '(s)', [this._window?.wm_class ?? '']);
    }

    _answer(what) {
        if (what === 'windows') {
            const windows = global.get_window_actors().map(actor => actor.meta_window).filter(window => window?.wm_class && !window.skip_taskbar);
            this._send('Windows', '(s)', [JSON.stringify(windows.map(window => ({
                class: window.wm_class,
                title: window.wm_class.startsWith('steam_app_') ? window.title : '',
            })))]);
        } else if (what === 'pointer') {
            const [x, y] = global.get_pointer();
            this._send('Pointer', '(iiii)', [x, y, global.screen_width, global.screen_height]);
        } else if (what === 'focus') {
            const ours = global.get_window_actors().map(actor => actor.meta_window).find(window => window?.wm_class === 'kvikk');
            if (ours)
                Main.activateWindow(ours);
        }
    }

    _send(method, type, values) {
        this._bus?.call(this._owner, PATH, NAME, method, new GLib.Variant(type, values), null, Gio.DBusCallFlags.NO_AUTO_START, 1000, null,
            (bus, result) => {
                try {
                    bus.call_finish(result);
                } catch {
                    // Kvikk is closing.
                }
            });
    }
}
