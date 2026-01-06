#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Windows::Networking;
using namespace Windows::Networking::Sockets;
using namespace Windows::Storage::Streams;
using namespace Windows::Storage;
using namespace Windows::Data::Json;

// To learn more about WinUI, the WinUI project structure,
// and more about our project templates, see: http://aka.ms/winui-project-info.

namespace winrt::TCPIP_TESTER::implementation
{
    MainWindow::MainWindow()
    {
        InitializeComponent();
        m_uiContext = winrt::apartment_context();

        if (!m_presets)
        {
            m_presets = winrt::single_threaded_observable_vector<winrt::hstring>();
        }

        if (auto combo = PresetComboBox())
        {
            combo.ItemsSource(m_presets);
        }

        InitializePresetsAsync();
    }

    // 저장된 프리셋 파일을 초기화한다.
    winrt::fire_and_forget MainWindow::InitializePresetsAsync()
    {
        auto lifetime = get_strong();

        try
        {
            m_localFolder = ApplicationData::Current().LocalFolder();
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[WARN] Unable to access local storage: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
            co_return;
        }
        catch (...)
        {
            AppendLog(winrt::hstring(L"[WARN] Unable to access local storage."));
            co_return;
        }

        co_await LoadPresetsFromFileAsync();
    }

    // 연결 버튼을 눌렀을 때 현재 모드에 따라 동작한다.
    winrt::fire_and_forget MainWindow::ConnectButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();

        auto address = IpInput().Text();
        auto portText = PortInput().Text();
        winrt::hstring normalizedPort;

        if (!ValidateEndpoint(address, portText, normalizedPort))
        {
            UpdateUiState();
            co_return;
        }

        if (m_mode == ConnectionMode::Server)
        {
            if (m_listener)
            {
                AppendLog(winrt::hstring(L"[WARN] Server is already listening."));
                co_return;
            }

            UpdateUiState(true);

            std::wstring starting = L"[INFO] Starting server on port ";
            starting += normalizedPort.c_str();
            AppendLog(winrt::hstring{ starting });

            StartServerAsync(normalizedPort);
            co_return;
        }

        if (m_isConnected)
        {
            AppendLog(winrt::hstring(L"[WARN] Already connected to a remote host."));
            co_return;
        }

        UpdateUiState(true);

        std::wstring connecting = L"[INFO] Connecting ";
        connecting += address.c_str();
        connecting += L":";
        connecting += normalizedPort.c_str();
        AppendLog(winrt::hstring{ connecting });

        HostName host{ nullptr };

        try
        {
            host = HostName(address);
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[ERROR] Invalid IP address: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
            UpdateUiState();
            co_return;
        }

        StreamSocket socket;

        try
        {
            co_await socket.ConnectAsync(host, normalizedPort);
            m_socket = socket;
            m_writer = DataWriter(m_socket.OutputStream());
            m_writer.UnicodeEncoding(UnicodeEncoding::Utf8);
            m_isConnected = true;

            std::wstring success = L"[INFO] Connected ";
            success += address.c_str();
            success += L":";
            success += normalizedPort.c_str();
            AppendLog(winrt::hstring{ success });

            UpdateUiState();
            StartReceiveLoop();
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[ERROR] Connection failed: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
            ResetSocket();
            UpdateUiState();
        }
    }

    // 사용자가 수동으로 중단했을 때 상태를 초기화한다.
    void MainWindow::DisconnectButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_mode == ConnectionMode::Server)
        {
            if (!m_listener && !m_isConnected)
            {
                return;
            }

            AppendLog(winrt::hstring(L"[INFO] Server stopped by user."));
            ResetSocket(false);
            UpdateUiState();
            return;
        }

        if (!m_isConnected && !m_socket)
        {
            return;
        }

        AppendLog(winrt::hstring(L"[INFO] Disconnected by user."));
        ResetSocket();
        UpdateUiState();
    }

    // 송신 버튼을 눌렀을 때 문자열을 UTF-8 로 전송한다.
    winrt::fire_and_forget MainWindow::SendButton_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto lifetime = get_strong();

        if (!m_isConnected || !m_writer)
        {
            AppendLog(winrt::hstring(L"[WARN] Not connected; unable to send."));
            co_return;
        }

        auto text = SendInput().Text();
        if (text.empty())
        {
            AppendLog(winrt::hstring(L"[INFO] Enter a string to send."));
            co_return;
        }

        std::string payload = winrt::to_string(text);
        auto newlineFlag = AppendNewLineCheckBox().IsChecked();
        if (newlineFlag && newlineFlag.Value())
        {
            payload.append("\r\n");
        }

        std::vector<uint8_t> bytes(payload.begin(), payload.end());
        if (!bytes.empty())
        {
            winrt::array_view<uint8_t const> view(bytes.data(), bytes.data() + bytes.size());
            m_writer.WriteBytes(view);
        }

        try
        {
            co_await m_writer.StoreAsync();
            co_await m_writer.FlushAsync();

            std::wstring log = L"[SEND] ";
            log += text.c_str();
            AppendLog(winrt::hstring{ log });
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[ERROR] Send failed: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
            ResetSocket();
            UpdateUiState();
        }
    }

    // 모드 콤보박스 변경 시 클라이언트/서버 상태를 전환한다.
    void MainWindow::ModeComboBox_SelectionChanged(IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&)
    {
        auto combo = ModeComboBox();
        if (!combo)
        {
            return;
        }

        auto newMode = combo.SelectedIndex() == 1 ? ConnectionMode::Server : ConnectionMode::Client;
        if (newMode == m_mode)
        {
            return;
        }

        if (newMode == ConnectionMode::Client)
        {
            ResetSocket(false);
            AppendLog(winrt::hstring(L"[INFO] Switched to client mode."));
        }
        else
        {
            ResetSocket();
            AppendLog(winrt::hstring(L"[INFO] Switched to server mode."));
        }

        m_mode = newMode;
        UpdateUiState();
    }

    // 프리셋 콤보박스에서 문자열을 선택했을 때 입력창에 복사한다.
    void MainWindow::PresetComboBox_SelectionChanged(IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&)
    {
        auto combo = PresetComboBox();
        if (!combo)
        {
            return;
        }

        auto selected = combo.SelectedItem();
        if (!selected)
        {
            return;
        }

        winrt::hstring text{};

        try
        {
            text = winrt::unbox_value<winrt::hstring>(selected);
        }
        catch (...)
        {
            return;
        }

        if (auto editor = SendInput())
        {
            editor.Text(text);
        }
    }

    // 현재 입력 내용을 프리셋 목록에 저장한다.
    void MainWindow::SavePresetButton_Click(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&)
    {
        auto editor = SendInput();
        auto combo = PresetComboBox();
        if (!editor || !combo)
        {
            return;
        }

        auto text = editor.Text();
        if (text.empty())
        {
            AppendLog(winrt::hstring(L"[INFO] Enter text before saving a preset."));
            return;
        }

        if (!m_presets)
        {
            m_presets = winrt::single_threaded_observable_vector<winrt::hstring>();
            combo.ItemsSource(m_presets);
        }

        auto size = m_presets.Size();
        for (uint32_t i = 0; i < size; ++i)
        {
            if (m_presets.GetAt(i) == text)
            {
                AppendLog(winrt::hstring(L"[INFO] Preset already exists; selected in list."));
                combo.SelectedIndex(i);
                return;
            }
        }

        m_presets.Append(text);
        combo.SelectedIndex(m_presets.Size() - 1);

        std::wstring log = L"[INFO] Saved preset: ";
        log += text.c_str();
        AppendLog(winrt::hstring{ log });

        SavePresetsToFileAsync();
    }

    // 선택된 프리셋을 현재 입력값으로 수정한다.
    void MainWindow::UpdatePresetButton_Click(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&)
    {
        auto combo = PresetComboBox();
        auto editor = SendInput();
        if (!combo || !editor || !m_presets)
        {
            return;
        }

        auto index = combo.SelectedIndex();
        if (index < 0 || static_cast<uint32_t>(index) >= m_presets.Size())
        {
            AppendLog(winrt::hstring(L"[INFO] Select a preset to update."));
            return;
        }

        auto text = editor.Text();
        if (text.empty())
        {
            AppendLog(winrt::hstring(L"[INFO] Enter text before updating the preset."));
            return;
        }

        for (uint32_t i = 0; i < m_presets.Size(); ++i)
        {
            if (static_cast<int32_t>(i) == index)
            {
                continue;
            }

            if (m_presets.GetAt(i) == text)
            {
                AppendLog(winrt::hstring(L"[INFO] A preset with the same content already exists."));
                combo.SelectedIndex(i);
                return;
            }
        }

        m_presets.SetAt(static_cast<uint32_t>(index), text);

        std::wstring log = L"[INFO] Updated preset to: ";
        log += text.c_str();
        AppendLog(winrt::hstring{ log });

        SavePresetsToFileAsync();
    }

    // 선택된 프리셋을 삭제한다.
    void MainWindow::DeletePresetButton_Click(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&)
    {
        auto combo = PresetComboBox();
        if (!combo || !m_presets || m_presets.Size() == 0)
        {
            AppendLog(winrt::hstring(L"[INFO] No presets available to delete."));
            return;
        }

        auto index = combo.SelectedIndex();
        if (index < 0 || static_cast<uint32_t>(index) >= m_presets.Size())
        {
            AppendLog(winrt::hstring(L"[INFO] Select a preset before deleting."));
            return;
        }

        auto removed = m_presets.GetAt(static_cast<uint32_t>(index));
        m_presets.RemoveAt(static_cast<uint32_t>(index));
        combo.SelectedIndex(-1);

        AppendLog(winrt::hstring(std::wstring(L"[INFO] Deleted preset: ") + removed.c_str()));
        SavePresetsToFileAsync();
    }

    // 서버 모드일 때 지정 포트에서 대기한다.
    winrt::fire_and_forget MainWindow::StartServerAsync(winrt::hstring const& port)
    {
        auto lifetime = get_strong();

        try
        {
            StreamSocketListener listener;
            listener = StreamSocketListener();

            auto weakThis = get_weak();
            auto token = listener.ConnectionReceived([weakThis](StreamSocketListener const& sender, StreamSocketListenerConnectionReceivedEventArgs const& args)
                {
                    if (auto self = weakThis.get())
                    {
                        self->OnConnectionReceived(sender, args);
                    }
                });

            co_await listener.BindServiceNameAsync(port);

            m_listener = listener;
            m_listenerToken = token;
            m_isListenerRegistered = true;

            std::wstring message = L"[INFO] Listening on port ";
            message += port.c_str();
            message += L". Waiting for client...";
            AppendLog(winrt::hstring{ message });

            UpdateUiState();
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[ERROR] Failed to start server: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
            StopServer();
            UpdateUiState();
        }
    }

    // 서버 모드에서 클라이언트 연결이 들어왔을 때 처리한다.
    winrt::fire_and_forget MainWindow::OnConnectionReceived(StreamSocketListener const&, StreamSocketListenerConnectionReceivedEventArgs const& args)
    {
        auto lifetime = get_strong();
        co_await m_uiContext;

        if (m_isConnected)
        {
            AppendLog(winrt::hstring(L"[WARN] Additional client rejected because a session is already active."));
            try
            {
                args.Socket().Close();
            }
            catch (...)
            {
            }
            co_return;
        }

        m_socket = args.Socket();
        m_writer = DataWriter(m_socket.OutputStream());
        m_writer.UnicodeEncoding(UnicodeEncoding::Utf8);
        m_isConnected = true;

        std::wstring log = L"[INFO] Client connected";
        auto info = m_socket.Information();
        auto remoteAddress = info ? info.RemoteAddress() : nullptr;
        if (remoteAddress)
        {
            log += L" from ";
            log += remoteAddress.DisplayName().c_str();
        }
        log += L".";
        AppendLog(winrt::hstring{ log });

        UpdateUiState();
        StartReceiveLoop();
    }

    // 서버에서 오는 데이터를 지속적으로 수신한다.
    winrt::fire_and_forget MainWindow::StartReceiveLoop()
    {
        auto lifetime = get_strong();

        if (!m_socket)
        {
            co_return;
        }

        DataReader reader(m_socket.InputStream());
        reader.InputStreamOptions(InputStreamOptions::Partial);
        constexpr uint32_t bufferSize = 1024;

        while (m_isConnected)
        {
            uint32_t bytesRead = 0;

            try
            {
                bytesRead = co_await reader.LoadAsync(bufferSize);
            }
            catch (winrt::hresult_error const& ex)
            {
                std::wstring error = L"[ERROR] Receive failed: ";
                error += ex.message().c_str();
                AppendLog(winrt::hstring{ error });
                ResetSocket();
                UpdateUiState();
                co_return;
            }

            if (bytesRead == 0)
            {
                AppendLog(winrt::hstring(L"[INFO] Remote endpoint closed the connection."));
                ResetSocket();
                UpdateUiState();
                co_return;
            }

            winrt::com_array<uint8_t> buffer(bytesRead);
            reader.ReadBytes(buffer);

            std::string chunk(buffer.begin(), buffer.end());
            winrt::hstring decoded;

            try
            {
                decoded = winrt::to_hstring(std::string_view(chunk.data(), chunk.size()));
            }
            catch (...)
            {
                decoded = L"<Unable to decode as UTF-8>";
            }

            std::wstring log = L"[RECV] ";
            log += decoded.c_str();
            AppendLog(winrt::hstring{ log });
        }
    }

    // 소켓과 작성기를 정리하고 상태를 초기화한다.
    void MainWindow::ResetSocket(bool keepListener)
    {
        m_isConnected = false;

        if (m_writer)
        {
            try
            {
                m_writer.DetachStream();
            }
            catch (...)
            {
            }
            m_writer = nullptr;
        }

        if (m_socket)
        {
            try
            {
                m_socket.Close();
            }
            catch (...)
            {
            }
            m_socket = nullptr;
        }

        if (!keepListener)
        {
            StopServer();
        }
    }

    // 서버 리스너를 종료한다.
    void MainWindow::StopServer()
    {
        if (m_listener && m_isListenerRegistered)
        {
            m_listener.ConnectionReceived(m_listenerToken);
            m_listenerToken = {};
            m_isListenerRegistered = false;
        }

        if (m_listener)
        {
            try
            {
                m_listener.Close();
            }
            catch (...)
            {
            }
            m_listener = nullptr;
        }
    }

    // 로컬 파일에서 프리셋을 로드한다.
    winrt::Windows::Foundation::IAsyncAction MainWindow::LoadPresetsFromFileAsync()
    {
        auto lifetime = get_strong();

        if (!m_localFolder || !m_presets)
        {
            co_return;
        }

        try
        {
            auto item = co_await m_localFolder.TryGetItemAsync(m_presetsFileName);
            auto file = item ? item.try_as<StorageFile>() : nullptr;
            if (!file)
            {
                co_return;
            }

            auto text = co_await FileIO::ReadTextAsync(file);
            if (text.empty())
            {
                co_return;
            }

            auto array = JsonArray::Parse(text);
            m_presets.Clear();
            for (auto const& node : array)
            {
                if (node.ValueType() == JsonValueType::String)
                {
                    m_presets.Append(node.GetString());
                }
            }

            if (auto combo = PresetComboBox())
            {
                combo.SelectedIndex(-1);
            }

            AppendLog(winrt::hstring(L"[INFO] Presets loaded from disk."));
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[WARN] Failed to load presets: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
        }
        catch (...)
        {
            AppendLog(winrt::hstring(L"[WARN] Failed to load presets due to unexpected error."));
        }

        co_return;
    }

    // 현재 프리셋 목록을 로컬 파일에 저장한다.
    winrt::Windows::Foundation::IAsyncAction MainWindow::SavePresetsToFileAsync()
    {
        auto lifetime = get_strong();

        if (!m_localFolder || !m_presets)
        {
            co_return;
        }

        try
        {
            auto file = co_await m_localFolder.CreateFileAsync(m_presetsFileName, CreationCollisionOption::OpenIfExists);
            JsonArray array;
            for (auto const& value : m_presets)
            {
                array.Append(JsonValue::CreateStringValue(value));
            }

            co_await FileIO::WriteTextAsync(file, array.Stringify());
        }
        catch (winrt::hresult_error const& ex)
        {
            std::wstring error = L"[WARN] Failed to save presets: ";
            error += ex.message().c_str();
            AppendLog(winrt::hstring{ error });
        }
        catch (...)
        {
            AppendLog(winrt::hstring(L"[WARN] Failed to save presets due to unexpected error."));
        }

        co_return;
    }

    // 버튼 활성화와 상태 텍스트를 최신화한다.
    void MainWindow::UpdateUiState(bool isConnecting)
    {
        auto isListening = static_cast<bool>(m_listener);

        if (auto connectButton = ConnectButton())
        {
            if (m_mode == ConnectionMode::Server)
            {
                connectButton.Content(box_value(L"Start Server"));
                connectButton.IsEnabled(!isListening && !isConnecting);
            }
            else
            {
                connectButton.Content(box_value(L"Connect"));
                connectButton.IsEnabled(!m_isConnected && !isConnecting);
            }
        }

        if (auto ipBox = IpInput())
        {
            ipBox.IsEnabled(m_mode == ConnectionMode::Client);
        }

        if (auto disconnectButton = DisconnectButton())
        {
            disconnectButton.Content(box_value(m_mode == ConnectionMode::Server ? L"Stop Server" : L"Disconnect"));
            if (m_mode == ConnectionMode::Server)
            {
                disconnectButton.IsEnabled(isListening);
            }
            else
            {
                disconnectButton.IsEnabled(m_isConnected);
            }
        }

        if (auto sendButton = SendButton())
        {
            sendButton.IsEnabled(m_isConnected);
        }

        if (auto statusBlock = StatusTextBlock())
        {
            if (m_mode == ConnectionMode::Server)
            {
                if (isConnecting)
                {
                    statusBlock.Text(L"Starting server...");
                }
                else if (m_isConnected)
                {
                    statusBlock.Text(L"Client connected");
                }
                else if (isListening)
                {
                    statusBlock.Text(L"Listening");
                }
                else
                {
                    statusBlock.Text(L"Stopped");
                }
            }
            else
            {
                if (isConnecting)
                {
                    statusBlock.Text(L"Connecting...");
                }
                else
                {
                    statusBlock.Text(m_isConnected ? L"Connected" : L"Disconnected");
                }
            }
        }
    }

    // 로그 리스트뷰에 메시지를 추가하고 자동 스크롤을 수행한다.
    void MainWindow::AppendLog(winrt::hstring const& message)
    {
        if (auto list = LogList())
        {
            auto items = list.Items();
            items.Append(winrt::box_value(message));

            constexpr uint32_t maxItems = 500;
            while (items.Size() > maxItems)
            {
                items.RemoveAt(0);
            }

            auto size = items.Size();
            if (size > 0)
            {
                list.ScrollIntoView(items.GetAt(size - 1));
            }
        }
    }

    // 사용자가 입력한 주소와 포트가 올바른지 검증한다.
    bool MainWindow::ValidateEndpoint(winrt::hstring const& address, winrt::hstring const& portText, winrt::hstring& normalizedPort)
    {
        if (m_mode == ConnectionMode::Client && address.empty())
        {
            AppendLog(winrt::hstring(L"[ERROR] Target address cannot be empty."));
            return false;
        }

        if (portText.empty())
        {
            AppendLog(winrt::hstring(L"[ERROR] Port cannot be empty."));
            return false;
        }

        std::wstring portValue{ portText.c_str() };
        try
        {
            int portNumber = std::stoi(portValue);
            if (portNumber < 1 || portNumber > 65535)
            {
                AppendLog(winrt::hstring(L"[ERROR] Port must be between 1 and 65535."));
                return false;
            }

            normalizedPort = winrt::to_hstring(portNumber);
            return true;
        }
        catch (...)
        {
            AppendLog(winrt::hstring(L"[ERROR] Port must be numeric."));
            return false;
        }
    }

}
