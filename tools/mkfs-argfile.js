// Invoke mkfs.js with its command-line arguments loaded from a JSON file.
// Windows caps a process command line at 32 KiB, while a Linux runtime tree
// such as QQ contains more than a thousand file mappings.
const fs = require('fs');
const args = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
process.argv = [process.argv[0], require('path').join(__dirname, 'mkfs.js'), ...args];
require('./mkfs.js');
