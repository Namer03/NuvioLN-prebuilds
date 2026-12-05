// OWN-WINDOW HOST of the Nuvio .tpk (NuvioTpk60 and NuvioTpk on the mpv test
// branch, NV_JANELA_PROPRIA; claude/mpv-tizen-PLAN.md, 2026-12-05).
//
// No NUI: a plain CoreUIApplication (KhooLy's probe, fluxa native/tizen-esprobe).
// On the main thread it loads libnuvio.so (same route as Program.cs, auto-update
// included), asks C to open the app's ONE Ecore_Wl2 window
// (nv_tpk_janela_criar, src/tpk_janela.c: window, Window mode, media keys,
// Ecore key events, the native EGL window) and starts the app
// (nv_tpk_iniciar). The C app thread then owns its EGL context and swaps by
// itself: there is no per-frame handoff any more. The Samsung player binds to
// the same window (Video.cs LigaDisplay); mpv too (video_mpv_tpk.c). The
// Samsung keyboard goes through Ecore IMF in C (nv_tpk_teclado_registrar),
// replacing Voz.cs. No fallback to the NUI host in these packages (owner).
//
// Steps go to data/tpk-etapas.txt ("host ..." here, "native ..." from C).
#if NV_JANELA_PROPRIA
#pragma warning disable CS0618
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using Tizen.Applications;
using IOPath = System.IO.Path;

namespace NuvioTpk
{
    class Program : CoreUIApplication
    {
        [DllImport("libnuvio.so")] static extern int nv_tpk_janela_criar(string dados);
        [DllImport("libnuvio.so")] static extern int nv_tpk_janela_largura();
        [DllImport("libnuvio.so")] static extern int nv_tpk_janela_altura();
        [DllImport("libnuvio.so")] static extern int nv_tpk_iniciar(string arte, string dados, int w, int h);
        [DllImport("libnuvio.so")] static extern void nv_tpk_log(string linha);
        [DllImport("libnuvio.so")] static extern void nv_tpk_ciclo(int memoria);
        [DllImport("libnuvio.so")] static extern void nv_tpk_visivel(int visivel);
        [DllImport("libnuvio.so")] static extern int nv_tpk_terminou();
        [DllImport("libnuvio.so")] static extern void nv_tpk_teclado_registrar();
        [DllImport("libnuvio.so")] static extern void nv_tpk_teclado_cancelar();
        [DllImport("libdl.so.2")] static extern IntPtr dlopen(string path, int flags);
        [DllImport("libdl.so.2")] static extern IntPtr dlerror();
        [DllImport("libcapi-appfw-application.so.0")] static extern IntPtr app_get_data_path();
        [DllImport("libc.so.6")] static extern void free(IntPtr pointer);
        [DllImport("libc.so.6")] static extern int setenv(string name, string value, int overwrite);
        [DllImport("libc.so.6", EntryPoint = "_exit")] static extern void c_exit(int code);

        // Main-thread posting without relying on a SynchronizationContext
        // (plyn: unverified on CoreUIApplication): the Ecore main loop's own call.
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] delegate void EcoreCb(IntPtr data);
        [DllImport("libecore.so.1")] static extern void ecore_main_loop_thread_safe_call_async(EcoreCb cb, IntPtr data);
        static readonly EcoreCb cbPrincipal = RodaPrincipal;
        static void RodaPrincipal(IntPtr d)
        {
            var h = GCHandle.FromIntPtr(d);
            var a = (Action)h.Target;
            h.Free();
            try { a(); } catch (Exception e) { Etapa("note main-thread task threw " + e.GetType().Name + ": " + e.Message); }
        }
        static void Principal(Action a)
        {
            var h = GCHandle.Alloc(a);
            try { ecore_main_loop_thread_safe_call_async(cbPrincipal, GCHandle.ToIntPtr(h)); }
            catch (Exception e) { h.Free(); Etapa("note main-thread post failed " + e.GetType().Name + ": " + e.Message); }
        }

#if NV_API8
        const string Host = "api8-own-window";
#else
        const string Host = "api11-own-window";
#endif
        // Samsung TV Plus under the app (#137): the NUI API11 host played res/silencio.mp4.
#if NV_API8
        const bool PRIME_AUDIO = false;
#else
        const bool PRIME_AUDIO = true;
#endif
        const int SAIDA_PRAZO_MS = 4000;

        int W = 1920, H = 1080;
        Video video;
        static bool soCarregada;
        volatile bool fim, saindo, soltou, pausado;
        Timer vigia;
        int tiques;
        bool tvLogada;

        protected override void OnCreate()
        {
            Etapa("begin own-oncreate");
            base.OnCreate();
            Etapa("ok own-oncreate sync-context=" + (SynchronizationContext.Current != null ? SynchronizationContext.Current.GetType().Name : "none"));
            string dados = DirectoryInfo.Data;
            if (string.IsNullOrEmpty(etapasArq)) etapaAnterior = RodarEtapas(dados);
            Etapa("note launch host=" + Host + " " + RuntimeInformation.FrameworkDescription + " tv=" + Tv() +
                  " main-thread " + Thread.CurrentThread.ManagedThreadId);
            try { Arranca(dados); }
            catch (Exception e) { Erro("launch threw " + e.GetType().Name + ": " + e.Message); }
        }

        void Arranca(string dados)
        {
            string arte = IOPath.Combine(DirectoryInfo.Resource, "art");
            string so = IOPath.Combine(IOPath.GetFullPath(IOPath.Combine(DirectoryInfo.Resource, "..")), "lib", "libnuvio.so");
            Etapa("note native-library path=" + so + " exists=" + File.Exists(so));
            Etapa("begin dlopen-so");
            bool carregou = false;
            try
            {
                string staged = NvCarga.DecidirStaged(dados, NvCarga.VersaoEmpacotada(DirectoryInfo.Resource), out string _);
                if (staged != null && !NvCarga.PodeRotear())
                    Etapa("note staged lib skipped: runtime cannot route DllImport");
                else if (staged != null)
                {
                    IntPtr h = NvCarga.MemfdDlopen(File.ReadAllBytes(staged), out string _);
                    if (h == IntPtr.Zero) { Etapa("note staged lib failed, using the bundled one"); NvCarga.ApagarStaged(dados); }
                    else if (NvCarga.RotearDllImport(typeof(Program).Assembly, h, out string falhaRota))
                    { carregou = true; Etapa("note loaded staged lib by memfd, DllImport routed to it"); }
                    else { Etapa("note staged lib loaded but DllImport routing failed (" + falhaRota + "), using the bundled one"); NvCarga.ApagarStaged(dados); }
                }
            }
            catch { try { NvCarga.ApagarStaged(dados); } catch { } carregou = false; }
            if (!carregou)
            {
                dlerror();
                if (dlopen(so, 2 | 0x100) == IntPtr.Zero)
                {
                    string e = Marshal.PtrToStringAnsi(dlerror());
                    Etapa("fail dlopen-so " + e);
                    Erro("The TV did not let Nuvio load its native library: " + e);
                    return;
                }
            }
            soCarregada = true;
            Etapa("ok dlopen-so");

            // The window first: the app's first frame and the player need it.
            Etapa("begin own-window-host");
            int rj;
            try { rj = nv_tpk_janela_criar(dados); }
            catch (EntryPointNotFoundException e)
            {
                // An auto-updated libnuvio.so without the own window: nothing to draw into.
                Etapa("fail own-window-host libnuvio.so has no nv_tpk_janela_criar: " + e.Message);
                NvCarga.ApagarStaged(dados);
                Erro("This Nuvio library has no own window (staged update removed; reopen Nuvio).");
                return;
            }
            if (rj != 0) { Etapa("fail own-window-host " + rj); Erro("Nuvio could not open its window (" + rj + "). Diagnostics: data/tpk-etapas.txt."); return; }
            W = nv_tpk_janela_largura(); H = nv_tpk_janela_altura();
            Etapa("ok own-window-host " + W + "x" + H);

            Etapa("begin video-init");
            try { video = new Video(null, Principal, dados, W, H); }
            catch (Exception e) { Etapa("fail video-init " + e.GetType().Name + ": " + e.Message); Erro("Nuvio could not start the player."); return; }
            Etapa("ok video-init");

            Etapa("begin nv_tpk_iniciar");
            try
            {
                try { setenv("NUVIO_TV_MODEL", Tv().Split(' ')[0], 1); } catch { }
                if (nv_tpk_iniciar(arte, dados, W, H) != 0) throw new Exception("nv_tpk_iniciar failed");
            }
            catch (Exception e)
            {
                try { File.WriteAllText(IOPath.Combine(dados, "tpk-erro.txt"), e.ToString()); } catch { }
                Etapa("fail nv_tpk_iniciar " + e.GetType().Name + ": " + e.Message);
                Erro("Nuvio could not start.");
                return;
            }
            Etapa("ok nv_tpk_iniciar");
            try { nv_tpk_teclado_registrar(); Etapa("ok keyboard-imf-registered"); }
            catch (Exception e) { Etapa("note keyboard-imf " + e.GetType().Name + ": " + e.Message); }
            try { Apps.Registrar(Principal); } catch (Exception e) { Etapa("note apps-init " + e.GetType().Name); }
            NvCarga.LimparAntigos(dados);
            if (carregou) Etapa("note staged lib routes=" + NvCarga.RotaUsos);
            if (etapaAnterior != null) Etapa("note previous launch stopped at: " + etapaAnterior);

            // 250 ms watchdog on the main thread: exit when main() returned, the
            // player's tick, the [tv] line.
            vigia = new Timer(_ => Principal(Tique), null, 250, 250);
            video.IniciaRelogio(() => fim);
            if (PRIME_AUDIO)
            {
                string arq = IOPath.Combine(DirectoryInfo.Resource, "silencio.mp4");
                new Timer(_ => Principal(() => { try { if (!fim && video != null) video.PrimeAudio(arq); } catch (Exception ex) { video?.Log("[audio] prime fail " + ex.GetType().Name + ": " + ex.Message); } }),
                          null, 1500, Timeout.Infinite);
            }
            Etapa("begin first-frame");
        }

        void Tique()
        {
            if (saindo) return;
            int t = 0;
            try { t = nv_tpk_terminou(); } catch { }
            if (t != 0 && !fim) { fim = true; Etapa("note app ended (main returned)"); Sair("app ended"); return; }
            video?.Tique();
            if (!tvLogada && ++tiques >= 12) { LogaTv(); tvLogada = true; }
        }

        static string Tv()
        {
            string versao = null, modelo = null;
            try { Tizen.System.Information.TryGetValue<string>("http://tizen.org/feature/platform.version", out versao); } catch { }
            try { Tizen.System.Information.TryGetValue<string>("http://tizen.org/system/model_name", out modelo); } catch { }
            return (modelo ?? "?") + " tizen=" + (versao ?? "?");
        }

        void LogaTv()
        {
            video.Log("[tv] modelo=" + Tv() + " host=" + Host + " dotnet=" + RuntimeInformation.FrameworkDescription + " tela=" + W + "x" + H);
            try
            {
                string ant = IOPath.Combine(DirectoryInfo.Data, "tpk-etapas-anterior.txt");
                if (!File.Exists(ant)) return;
                var linhas = File.ReadAllLines(ant);
                for (int i = Math.Max(0, linhas.Length - 80); i < linhas.Length; i++) video.Log("[etapa-anterior] " + linhas[i]);
            }
            catch { }
        }

        // No NUI to draw an error screen with: the reason goes to the steps
        // file and the log, and the app closes after 10 s (photo-less, but the
        // next launch's log carries the previous steps).
        void Erro(string motivo)
        {
            Etapa("note error: " + motivo);
            try { if (soCarregada) nv_tpk_log("[host] error: " + motivo); } catch { }
            new Timer(_ => Principal(() => Sair("error")), null, 10000, Timeout.Infinite);
        }

        protected override void OnPause()
        {
            pausado = true;
            Etapa("note pause");
            try { nv_tpk_teclado_cancelar(); } catch { }
            video?.AvisarFundo();
            try { nv_tpk_ciclo(0); } catch (EntryPointNotFoundException) { }
            video?.PausarPeloSistema();
            try { nv_tpk_visivel(0); } catch { }
            base.OnPause();
        }

        protected override void OnResume()
        {
            pausado = false;
            Etapa("note resume");
            base.OnResume();
            try { nv_tpk_visivel(1); } catch { }
            video?.Voltou("resume");
        }

        protected override void OnLowMemory(LowMemoryEventArgs e)
        {
            Etapa("note low-memory " + e.LowMemoryStatus);
            try { nv_tpk_ciclo(1); } catch (EntryPointNotFoundException) { }
            base.OnLowMemory(e);
        }

        protected override void OnAppControlReceived(AppControlReceivedEventArgs e)
        {
            string op = "?";
            try { op = e?.ReceivedAppControl?.Operation ?? "?"; } catch { }
            Etapa("note appcontrol op=" + op + " paused=" + pausado);
            try { base.OnAppControlReceived(e); } catch (Exception x) { Etapa("note appcontrol base threw " + x.GetType().Name + ": " + x.Message); }
            if (saindo || soltou) { Etapa("note appcontrol while exiting: finishing exit"); ArmaSaidaForcada("appcontrol while exiting"); Exit(); return; }
            // Some firmware relaunches without OnResume.
            if (pausado) { pausado = false; try { nv_tpk_visivel(1); } catch { } }
            video?.Voltou("appcontrol");
        }

        protected override void OnTerminate()
        {
            Etapa("note terminate");
            SoltaTudo("terminate");
            ArmaSaidaForcada("terminate");
            base.OnTerminate();
        }

        void Sair(string porque)
        {
            if (saindo) return;
            saindo = true;
            Etapa("note exit begin (" + porque + ")");
            SoltaTudo(porque);
            ArmaSaidaForcada(porque);
            Exit();
        }

        void SoltaTudo(string porque)
        {
            if (soltou) return;
            soltou = true;
            try { nv_tpk_teclado_cancelar(); } catch { }
            try { video?.Encerrar(); Etapa("note exit: player released (" + porque + ")"); }
            catch (Exception e) { Etapa("note exit: player failed " + e.GetType().Name + ": " + e.Message); }
            try { vigia?.Dispose(); } catch { }
        }

        bool forcadaArmada;
        void ArmaSaidaForcada(string porque)
        {
            if (forcadaArmada) return;
            forcadaArmada = true;
            new Thread(() =>
            {
                Thread.Sleep(SAIDA_PRAZO_MS);
                Etapa("note exit watchdog: process still alive " + SAIDA_PRAZO_MS + " ms after exit (" + porque + "), forcing _exit");
                try { c_exit(0); } catch { Environment.Exit(0); }
            }) { IsBackground = true, Name = "nuvio-saida" }.Start();
        }

        // ================= STEPS (as Program.cs) =================
        static string etapasArq = "";
        static readonly object travaEtapa = new object();
        static string etapaAnterior;
        static int etapasEscritas;
        static readonly System.Diagnostics.Stopwatch relogio = new System.Diagnostics.Stopwatch();

        static void Etapa(string linha)
        {
            if (string.IsNullOrEmpty(etapasArq)) return;
            if (Interlocked.Increment(ref etapasEscritas) > 400) return;
            string l = "host " + linha.Replace('\n', ' ') + " @" + (relogio.ElapsedMilliseconds / 1000.0).ToString("0.00") + "s";
            try { lock (travaEtapa) File.AppendAllText(etapasArq, l + "\n"); } catch { }
            if (soCarregada) { try { nv_tpk_log("[etapa] " + l); } catch { } }
        }

        static string RodarEtapas(string dados)
        {
            string atual = IOPath.Combine(dados, "tpk-etapas.txt");
            string anterior = IOPath.Combine(dados, "tpk-etapas-anterior.txt");
            string parou = null;
            try
            {
                if (File.Exists(atual))
                {
                    if (File.Exists(anterior)) File.Delete(anterior);
                    File.Move(atual, anterior);
                }
                if (File.Exists(anterior))
                {
                    string ultimaAberta = null;
                    foreach (var l in File.ReadAllLines(anterior))
                    {
                        var p = l.Split(new[] { ' ' }, 4, StringSplitOptions.RemoveEmptyEntries);
                        if (p.Length < 3) continue;
                        if (p[1] == "begin") ultimaAberta = p[2];
                        else if ((p[1] == "ok" || p[1] == "fail") && p[2] == ultimaAberta) ultimaAberta = null;
                    }
                    parou = ultimaAberta;
                }
            }
            catch { }
            etapasArq = atual;
            return parou;
        }

        static void Main(string[] args)
        {
            relogio.Start();
            try
            {
                IntPtr path = app_get_data_path();
                try
                {
                    string dados = Marshal.PtrToStringAnsi(path);
                    if (!string.IsNullOrEmpty(dados)) etapaAnterior = RodarEtapas(dados);
                }
                finally { if (path != IntPtr.Zero) free(path); }
            }
            catch (Exception e) { Console.Error.WriteLine("Startup trace unavailable: " + e.Message); }
            AppDomain.CurrentDomain.UnhandledException += (s, e) => Etapa("note unhandled " + e.ExceptionObject);
            // Lifecycle trace (src/tpk_vida.c): .NET's own shutdown is a step too.
            AppDomain.CurrentDomain.ProcessExit += (s, e) => Etapa("note process-exit (.NET runtime shutting down)");
            try { NetLog.Registrar(); } catch (Exception e) { Etapa("note netlog " + e.GetType().Name); }
            Etapa("note entry host=" + Host + " process=" + RuntimeInformation.ProcessArchitecture + " os=" + RuntimeInformation.OSArchitecture);
            try
            {
                Etapa("begin own-construct");
                var app = new Program();
                Etapa("ok own-construct");
                Etapa("begin own-run");
                app.Run(args);
                Etapa("ok own-run");
            }
            catch (Exception e) { Etapa("fail own-start " + e); throw; }
        }
    }
}
#endif
