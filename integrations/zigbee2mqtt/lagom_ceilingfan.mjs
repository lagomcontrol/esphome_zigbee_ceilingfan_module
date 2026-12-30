// Zigbee2MQTT definition: Lagom Control ceiling fan module (LC-CF-ZB1), firmware >= 1.0.0
// Optional external converter: copy to <z2m data dir>/external_converters/ and restart Z2M
// (Z2M 2.11+: `advanced: enable_external_js: true`).
//
// Without it, stock Z2M auto-generates a working device: a light, a low / medium / high fan and separate numbers.
// This gives Home Assistant one fan with its five speeds and direction, and names instead of numbers for the rest.
//
// Firmware endpoints: 1 fan, 2 light, 3 fan speed, 4 reverse, 5 fan power, 6 light power, 7 preset, 8 off timer,
// 9 fan model.
import * as m from 'zigbee-herdsman-converters/lib/modernExtend';
import * as exposes from 'zigbee-herdsman-converters/lib/exposes';

const e = exposes.presets;
const ea = exposes.access;

const AO = 'genAnalogOutput';
const DIRECTION = ['forward', 'reverse'];
const SPEEDS = 5; // the fan also accepts 6 and reports it back, but keeps running at the speed it was on
const PRESET = ['normal', 'eco', 'sleep'];
const MODEL = ['903', '1203', '1204', '1303', '1404', '1503'];
const POWER_ON = {0: 'off', 1: 'on', 2: 'toggle', 255: 'previous'};

// property -> endpoint, cluster, and the names for the values if it has any
const CONTROLS = {
    speed: {ep: 3, cluster: AO},
    direction: {ep: 4, cluster: 'genBinaryOutput', names: DIRECTION},
    preset: {ep: 7, cluster: AO, names: PRESET},
    off_timer: {ep: 8, cluster: AO},
    fan_model: {ep: 9, cluster: AO, names: MODEL},
};
const SENSORS = {5: 'fan_power', 6: 'light_power'};

const fromReport = ['attributeReport', 'readResponse'];
const fzControls = ['genAnalogOutput', 'genBinaryOutput'].map((cluster) => ({
    cluster,
    type: fromReport,
    convert: (model, msg) => {
        if (msg.data.presentValue === undefined) return;
        const found = Object.entries(CONTROLS).find(([, c]) => c.ep === msg.endpoint.ID && c.cluster === cluster);
        if (!found) return;
        const [key, {names}] = found;
        const value = Math.round(Number(msg.data.presentValue));
        // 0 means the fan is off, which `state` already says. Keep showing the speed it comes back on at.
        if (key === 'speed' && value === 0) return;
        if (key === 'speed' && value > SPEEDS) return; // still at the speed shown before
        const shown = names ? names[value] : value;
        return shown === undefined ? undefined : {[key]: shown};
    },
}));
const fzPower = {
    cluster: 'genAnalogInput',
    type: fromReport,
    convert: (model, msg) => {
        const key = SENSORS[msg.endpoint.ID];
        if (key && msg.data.presentValue !== undefined) return {[key]: Math.round(msg.data.presentValue * 10) / 10};
    },
};
const fzFanOnOff = {
    cluster: 'genOnOff',
    type: fromReport,
    convert: (model, msg) => {
        if (msg.endpoint.ID !== 1) return;
        const out = {};
        if (msg.data.onOff !== undefined) out.state = msg.data.onOff ? 'ON' : 'OFF';
        if (POWER_ON[msg.data.startUpOnOff]) out.power_on_behavior = POWER_ON[msg.data.startUpOnOff];
        return out;
    },
};

const tzControls = {
    key: Object.keys(CONTROLS),
    convertSet: async (entity, key, value, meta) => {
        const {ep, cluster, names} = CONTROLS[key];
        const number = names ? names.indexOf(String(value)) : Math.round(Number(value));
        if (!(number >= 0)) throw new Error(`${key} must be ${names ? `one of ${names.join(', ')}` : 'a number'}`);
        await meta.device.getEndpoint(ep).write(cluster, {presentValue: number});
        if (key !== 'speed') return {state: {[key]: value}};
        return {state: number === 0 ? {state: 'OFF'} : {state: 'ON', speed: number}};
    },
    convertGet: async (entity, key, meta) => {
        await meta.device.getEndpoint(CONTROLS[key].ep).read(CONTROLS[key].cluster, ['presentValue']);
    },
};
const tzFanOnOff = {
    key: ['state'],
    convertSet: async (entity, key, value, meta) => {
        const command = String(value).toLowerCase();
        if (!['on', 'off', 'toggle'].includes(command)) throw new Error('state must be ON, OFF or TOGGLE');
        // {"state": "ON", "speed": 4} is one step: setting a speed also turns the fan on
        if (command === 'on' && meta.message.speed > 0) return;
        await meta.device.getEndpoint(1).command('genOnOff', command, {}, {});
        if (command !== 'toggle') return {state: {state: command.toUpperCase()}};
    },
    convertGet: async (entity, key, meta) => {
        await meta.device.getEndpoint(1).read('genOnOff', ['onOff']);
    },
};
const tzFanPowerOn = {
    key: ['power_on_behavior'],
    convertSet: async (entity, key, value, meta) => {
        const id = Object.keys(POWER_ON).find((k) => POWER_ON[k] === value);
        if (id === undefined) throw new Error(`${key} must be one of ${Object.values(POWER_ON).join(', ')}`);
        await meta.device.getEndpoint(1).write('genOnOff', {startUpOnOff: Number(id)});
        return {state: {[key]: value}};
    },
    convertGet: async (entity, key, meta) => {
        await meta.device.getEndpoint(1).read('genOnOff', ['startUpOnOff']);
    },
};
// When the module comes back online, Z2M refreshes brightness and colour on the first endpoint, the fan, which has neither
// and logs an error. It picks the converter by key only, so this one catches that and asks the light. The empty endpoint
// list keeps it out of normal commands, which go to the light's own converter.
const refreshLight = {
    isModernExtend: true,
    toZigbee: [{
        key: ['brightness', 'color', 'color_temp'],
        endpoints: [],
        convertGet: async (entity, key, meta) => {
            const light = meta.device.getEndpoint(2);
            if (key === 'brightness') await light.read('genLevelCtrl', ['currentLevel']);
            else await light.read('lightingColorCtrl', ['colorTemperature']);
        },
    }],
};

const fan = {
    isModernExtend: true,
    exposes: [
        e.fan().withState('state').withSpeed(1, SPEEDS),
        e.enum('direction', ea.ALL, DIRECTION).withDescription('Forward for summer, reverse for winter'),
        e.enum('preset', ea.ALL, PRESET).withDescription('Fan preset'),
        e.numeric('off_timer', ea.ALL).withUnit('h').withValueMin(0).withValueMax(12).withValueStep(1)
            .withDescription('Turn the fan off after this many hours, 0 = no timer'),
        e.numeric('fan_power', ea.STATE).withUnit('W').withDescription('Fan power, estimated from the speed and fan model'),
        e.numeric('light_power', ea.STATE).withUnit('W').withDescription('Light power, estimated from the brightness'),
        e.enum('fan_model', ea.ALL, MODEL).withDescription('Used for the fan power estimate').withCategory('config'),
        e.power_on_behavior(['off', 'on', 'toggle', 'previous']).withDescription('What the fan does when its power comes back'),
    ],
    fromZigbee: [fzFanOnOff, ...fzControls, fzPower],
    toZigbee: [tzControls, tzFanOnOff, tzFanPowerOn],
    configure: [
        async (device, coordinatorEndpoint) => {
            // The module reports by itself, so a failure here only costs the first readings
            const ep1 = device.getEndpoint(1);
            await ep1.bind('genOnOff', coordinatorEndpoint);
            await ep1.read('genOnOff', ['onOff', 'startUpOnOff']);
            await device.getEndpoint(2).read('genOnOff', ['startUpOnOff']);
            for (const {ep, cluster} of Object.values(CONTROLS)) await device.getEndpoint(ep).read(cluster, ['presentValue']);
            for (const ep of Object.keys(SENSORS)) await device.getEndpoint(Number(ep)).read('genAnalogInput', ['presentValue']);
        },
    ],
};

// Z2M's Home Assistant fan only has on/off and speed, so add direction to it here. Z2M calls this for every
// entity of the device, with the MQTT topics already filled in.
const overrideHaDiscoveryPayload = (payload) => {
    const speedTopic = payload.percentage_command_topic;
    if (typeof speedTopic === 'string' && speedTopic.endsWith('/set/speed')) {
        const setTopic = speedTopic.slice(0, -'speed'.length);
        payload.direction_command_topic = `${setTopic}direction`;
        payload.direction_state_topic = payload.percentage_state_topic;
        payload.direction_value_template = "{{ value_json['direction'] | default('') }}";
    } else if (/\/set\/(direction|preset)$/.test(payload.command_topic)) {
        payload.enabled_by_default = false; // direction is on the fan already, and few people need eco / sleep
    }
};

export default {
    zigbeeModel: ['LC-CF-ZB1'],
    model: 'LC-CF-ZB1',
    vendor: 'Lagom Control',
    description: 'Ceiling fan module',
    ota: true,
    meta: {overrideHaDiscoveryPayload},
    extend: [
        m.deviceEndpoints({endpoints: {light: 2}}),
        refreshLight,
        // Before `fan`, so state_light goes to the light's own converter
        m.light({endpointNames: ['light'], colorTemp: {range: [200, 333]}, configureReporting: true}),
        fan,
    ],
};
