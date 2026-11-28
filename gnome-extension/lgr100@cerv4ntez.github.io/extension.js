// SPDX-License-Identifier: BSL-1.0
//
// LG 360 VR (R100) companion: a top bar icon that shows whether the headset
// is plugged in, has a video link and is in use by Monado, and starts the
// alignment tuning tool and the 3D video helper (lgr100-play).
//
// Everything it watches is cheap: two sysfs reads every few seconds for USB
// and the display link, and systemd's own D-Bus signals for the services.
// monado-ctl (to list running VR apps) only runs when the menu opens and
// Monado is already running; it would start Monado through its socket
// otherwise.

import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PanelMenu from 'resource:///org/gnome/shell/ui/panelMenu.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';

const TICK_SECONDS = 3;
const USB_ID = ['1004', '6374'];
const CONFIG_FILE = '/etc/lgr100/lgr100.conf';
const DEFAULT_CONNECTOR = 'DP-4';
const TUNE_APP = 'io.github.cerv4ntez.lgr100tune.desktop';
const PLAY_APP = 'io.github.cerv4ntez.lgr100play.desktop';
const UNITS = ['monado.service', 'lgr100-keepalive.service'];

const ManagerProxy = Gio.DBusProxy.makeProxyWrapper(`
<node><interface name="org.freedesktop.systemd1.Manager">
  <method name="Subscribe"/>
  <method name="LoadUnit"><arg type="s" direction="in"/><arg type="o" direction="out"/></method>
</interface></node>`);

const UnitProxy = Gio.DBusProxy.makeProxyWrapper(`
<node><interface name="org.freedesktop.systemd1.Unit">
  <property name="ActiveState" type="s" access="read"/>
</interface></node>`);

const decoder = new TextDecoder();

function readText(path) {
    try {
        const [ok, bytes] = GLib.file_get_contents(path);
        return ok ? decoder.decode(bytes).trim() : null;
    } catch {
        return null;
    }
}

function listDir(path) {
    const names = [];
    try {
        const en = Gio.File.new_for_path(path).enumerate_children('standard::name',
            Gio.FileQueryInfoFlags.NONE, null);
        let info;
        while ((info = en.next_file(null)) !== null)
            names.push(info.get_name());
        en.close(null);
    } catch {
        // missing directory: nothing there
    }
    return names;
}

function configuredConnector() {
    const text = readText(CONFIG_FILE) ?? '';
    const m = text.match(/^\s*LGR100_CONNECTOR\s*=\s*"?([^"\s]+)"?/m);
    return m ? m[1] : DEFAULT_CONNECTOR;
}

const Indicator = GObject.registerClass(
class Indicator extends PanelMenu.Button {
    _init(extension) {
        super._init(0.5, 'LG 360 VR');
        this._connector = configuredConnector();
        this._usbPath = null;      // sysfs dir of the headset while plugged in
        this._state = {usb: false, link: null, units: {}};
        this._apps = [];
        this._cancellable = new Gio.Cancellable();
        this._unitProxies = [];

        const iconFile = extension.dir.get_child('icons').get_child('lgr100-headset-symbolic.svg');
        this._icon = new St.Icon({
            gicon: new Gio.FileIcon({file: iconFile}),
            style_class: 'system-status-icon',
        });
        this.add_child(this._icon);

        this._buildMenu();
        this.menu.connect('open-state-changed', (_m, open) => {
            if (open) {
                this._tick();
                this._refreshApps();
            }
        });

        this._watchUnits();
        this._tickId = GLib.timeout_add_seconds(GLib.PRIORITY_DEFAULT, TICK_SECONDS, () => {
            this._tick();
            return GLib.SOURCE_CONTINUE;
        });
        this._tick();
    }

    _buildMenu() {
        const header = new PopupMenu.PopupBaseMenuItem({reactive: false});
        const box = new St.BoxLayout({orientation: Clutter.Orientation.VERTICAL, x_expand: true});
        box.add_child(new St.Label({text: 'LG 360 VR', style_class: 'lgr100-title'}));
        this._statusLabel = new St.Label({text: '', y_align: Clutter.ActorAlign.CENTER});
        this._statusLabel.clutter_text.line_wrap = true;
        box.add_child(this._statusLabel);
        this._appsLabel = new St.Label({text: '', style_class: 'lgr100-detail', visible: false});
        this._appsLabel.clutter_text.line_wrap = true;
        box.add_child(this._appsLabel);
        header.add_child(box);
        this.menu.addMenuItem(header);

        this.menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());
        this._playItem = new PopupMenu.PopupMenuItem('Play 3D video…');
        this._playItem.connect('activate', () => this._launch(PLAY_APP, 'lgr100-play'));
        this.menu.addMenuItem(this._playItem);
        this._tuneItem = new PopupMenu.PopupMenuItem('Alignment tuning');
        this._tuneItem.connect('activate', () => this._launch(TUNE_APP, 'lgr100-tune'));
        this.menu.addMenuItem(this._tuneItem);
    }

    // --- state -------------------------------------------------------------

    _findUsb() {
        if (this._usbPath && readText(`${this._usbPath}/idProduct`) === USB_ID[1] &&
            readText(`${this._usbPath}/idVendor`) === USB_ID[0])
            return true;
        this._usbPath = null;
        for (const name of listDir('/sys/bus/usb/devices')) {
            if (name.includes(':'))
                continue;
            const base = `/sys/bus/usb/devices/${name}`;
            if (readText(`${base}/idVendor`) === USB_ID[0] && readText(`${base}/idProduct`) === USB_ID[1]) {
                this._usbPath = base;
                return true;
            }
        }
        return false;
    }

    _linkStatus() {
        for (const name of listDir('/sys/class/drm')) {
            if (name.endsWith(`-${this._connector}`) && /^card\d+-/.test(name))
                return readText(`/sys/class/drm/${name}/status`) === 'connected';
        }
        return null; // connector not found
    }

    _tick() {
        this._state.usb = this._findUsb();
        this._state.link = this._linkStatus();
        this._sync();
    }

    _unitActive(unit) {
        const s = this._state.units[unit];
        return s === 'active' || s === 'reloading' || s === 'deactivating';
    }

    _sync() {
        const {usb, link} = this._state;
        const monado = this._unitActive('monado.service');
        const keepalive = this._unitActive('lgr100-keepalive.service');

        let status;
        let mode;
        if (!usb && !link) {
            status = 'Not connected';
            mode = 'absent';
        } else if (!link) {
            status = 'No video link. Use a USB-C port with DisplayPort, or replug the headset.';
            mode = 'absent';
        } else if (monado) {
            status = this._apps.length ? 'In use' : 'Ready, VR runtime running';
            mode = 'in-use';
        } else if (keepalive || !('lgr100-keepalive.service' in this._state.units)) {
            status = 'Ready';
            mode = 'ready';
        } else {
            status = 'Connected, but nothing sends video to it (lgr100-keepalive is not running)';
            mode = 'ready';
        }
        if (link && !usb)
            status += ' (no USB connection to the headset: no tracking)';

        this._statusLabel.text = status;
        this._icon.remove_style_class_name('lgr100-absent');
        this._icon.remove_style_class_name('lgr100-in-use');
        if (mode === 'absent')
            this._icon.add_style_class_name('lgr100-absent');
        else if (mode === 'in-use')
            this._icon.add_style_class_name('lgr100-in-use');

        if (!monado)
            this._apps = [];
        this._appsLabel.text = this._apps.length ? `Running: ${this._apps.join(', ')}` : '';
        this._appsLabel.visible = this._apps.length > 0;

        const ready = usb && link;
        this._playItem.setSensitive(ready);
        this._tuneItem.setSensitive(ready);
    }

    // --- systemd services, event driven -------------------------------------

    async _watchUnits() {
        try {
            const manager = await new Promise((resolve, reject) => {
                const p = new ManagerProxy(Gio.DBus.session, 'org.freedesktop.systemd1',
                    '/org/freedesktop/systemd1', (proxy, error) => error ? reject(error) : resolve(proxy),
                    this._cancellable);
                return p;
            });
            await manager.SubscribeAsync();
            for (const unit of UNITS) {
                const [path] = await manager.LoadUnitAsync(unit);
                if (this._destroyed)
                    return;
                const proxy = await new Promise((resolve, reject) => {
                    return new UnitProxy(Gio.DBus.session, 'org.freedesktop.systemd1', path,
                        (p, error) => error ? reject(error) : resolve(p), this._cancellable);
                });
                if (this._destroyed)
                    return;
                const update = () => {
                    this._state.units[unit] = proxy.ActiveState;
                    if (unit === 'monado.service' && !this._unitActive(unit))
                        this._apps = [];
                    this._sync();
                };
                proxy.connectObject('g-properties-changed', update, this);
                this._unitProxies.push(proxy);
                update();
            }
        } catch (e) {
            if (!e.matches?.(Gio.IOErrorEnum, Gio.IOErrorEnum.CANCELLED))
                console.warn(`lgr100: cannot watch systemd units: ${e.message}`);
        }
    }

    // --- running VR apps (menu open only) -----------------------------------

    _refreshApps() {
        if (!this._unitActive('monado.service') || this._ctlRunning)
            return;
        let proc;
        try {
            proc = Gio.Subprocess.new(['monado-ctl'],
                Gio.SubprocessFlags.STDOUT_PIPE | Gio.SubprocessFlags.STDERR_SILENCE);
        } catch {
            return; // monado-ctl not installed
        }
        this._ctlRunning = true;
        const ownPid = Number(proc.get_identifier());
        proc.communicate_utf8_async(null, this._cancellable, (p, res) => {
            this._ctlRunning = false;
            let out;
            try {
                [, out] = p.communicate_utf8_finish(res);
            } catch {
                return;
            }
            if (this._destroyed)
                return;
            const apps = [];
            for (const m of (out ?? '').matchAll(/pid:\s*(\d+)/g)) {
                const pid = Number(m[1]);
                if (pid === ownPid || pid <= 0)
                    continue;
                const name = readText(`/proc/${pid}/comm`);
                if (name && name !== 'monado-ctl' && !apps.includes(name))
                    apps.push(name);
            }
            this._apps = apps;
            this._sync();
        });
    }

    // --- launching ----------------------------------------------------------

    _launch(desktopId, command) {
        const app = Shell.AppSystem.get_default().lookup_app(desktopId);
        if (app) {
            app.activate();
            return;
        }
        try {
            GLib.spawn_command_line_async(command);
        } catch (e) {
            Main.notifyError('LG 360 VR', `Cannot start ${command}: ${e.message}`);
        }
    }

    destroy() {
        this._destroyed = true;
        this._cancellable.cancel();
        GLib.source_remove(this._tickId);
        for (const proxy of this._unitProxies)
            proxy.disconnectObject(this);
        this._unitProxies = [];
        super.destroy();
    }
});

export default class Lgr100Extension extends Extension {
    enable() {
        this._indicator = new Indicator(this);
        Main.panel.addToStatusArea(this.uuid, this._indicator);
    }

    disable() {
        this._indicator?.destroy();
        this._indicator = null;
    }
}
