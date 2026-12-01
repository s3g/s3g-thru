try {
  await import('./app.mjs');
} catch (error) {
  const status = document.getElementById('connection-status');
  const message = document.getElementById('panel-message');
  status.textContent = 'Not linked';
  status.dataset.state = 'error';
  message.textContent = 'The browser editor could not load. Reload this tab to refresh its files.';
  message.dataset.error = 'true';
  document.getElementById('reconnect').onclick = () => location.reload();
  console.error('Thru editor startup:', error);
}
