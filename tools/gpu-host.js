// Windows QEMU bridge: COM2 carries only adapter telemetry, once per second.
// No network listener, no command channel, no guest-controlled command lines.
const net = require('node:net');
const { randomUUID } = require('node:crypto');
const { spawn } = require('node:child_process');
const { createInterface } = require('node:readline');

function connect(vm, pipe, executable) {
    let socket, meter, timer, attempts = 0, closed = false;
    function stop() {
        closed = true;
        clearTimeout(timer);
        socket?.destroy();
        meter?.kill();
    }
    function open() {
        if (closed || ++attempts > 60) return;
        socket = net.createConnection('\\\\.\\pipe\\' + pipe);
        socket.once('error', () => {
            if (!meter && !closed) timer = setTimeout(open, 250);
            else stop();
        });
        socket.on('data', () => {});
        socket.once('connect', () => {
            if (closed) return;
            const fields = 'name,utilization.gpu,memory.used,memory.total,temperature.gpu,driver_version,pci.bus_id';
            meter = spawn(executable, ['--query-gpu=' + fields, '--format=csv,noheader,nounits', '-l', '1'],
                {windowsHide:true, stdio:['ignore','pipe','ignore']});
            meter.on('error', stop);
            meter.once('exit', stop);
            createInterface({input:meter.stdout}).on('line', line => {
                const items = line.split(',').map(x => x.trim());
                if (items.length !== 7 || items.some(x => !x || x.includes('|'))) return;
                if (!closed && socket.writable && !socket.writableNeedDrain)
                    socket.write(items.join('|') + '\n', 'ascii');
            });
        });
    }
    vm.once('exit', stop);
    vm.once('error', stop);
    open();
}
module.exports = {connect};
if (require.main === module) {
    const [meter, qemu, ...args] = process.argv.slice(2);
    const pipe = 'statky-' + randomUUID();
    const vm = spawn(qemu, [...args, '-serial','pipe:' + pipe], {stdio:'inherit'});
    vm.once('error', err => {console.error(err.message);process.exitCode=1;});
    vm.once('exit', code => {process.exitCode=code ?? 1;});
    connect(vm, pipe, meter);
}
