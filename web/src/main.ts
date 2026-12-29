import { mount } from 'svelte';
import './app.css';
import App from './App.svelte';
import { LANG } from './lib/i18n';

document.documentElement.lang = LANG;

export default mount(App, { target: document.getElementById('app')! });
