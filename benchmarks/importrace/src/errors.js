for (let i = 0; i < 200000; i++)
  process.stderr.write(`error[file]: bad ${i} ${i}\n`);
