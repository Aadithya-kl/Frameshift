# Security

Please report vulnerabilities privately through GitHub's "Report a vulnerability" button
on the Security tab, not in a public issue. This is a one-person project, so there is no
guaranteed response time. Only the latest version is supported.

## What to know

- FrameShift runs as an ordinary user. It installs no service or driver, injects nothing
  into other processes and opens no network connection.
- It reads GPU queue statistics of the process you name. It does not read that process's
  memory.
- The dashboard and demo talk to the scheduler through named shared memory in your logon
  session. **Any program running as you can read the current prompt and reply there and can
  send commands.** Do not treat it as a security boundary.
- Model files are read by tinyinfer's loader. Only load files you trust.
