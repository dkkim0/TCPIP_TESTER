#pragma once

#include "MainWindow.g.h"

namespace winrt::TCPIP_TESTER::implementation
{
    // TCP 연결과 UI 상호작용을 담당하는 메인 윈도우
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();

        winrt::fire_and_forget ConnectButton_Click(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void DisconnectButton_Click(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        winrt::fire_and_forget SendButton_Click(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void ModeComboBox_SelectionChanged(IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& args);
        void PresetComboBox_SelectionChanged(IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& args);
        void SavePresetButton_Click(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void UpdatePresetButton_Click(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);
        void DeletePresetButton_Click(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& args);

    private:
        enum class ConnectionMode
        {
            Client,
            Server,
        };

        winrt::fire_and_forget InitializePresetsAsync();
        winrt::Windows::Foundation::IAsyncAction LoadPresetsFromFileAsync();
        winrt::Windows::Foundation::IAsyncAction SavePresetsToFileAsync();
        winrt::fire_and_forget StartReceiveLoop();
        winrt::fire_and_forget StartServerAsync(winrt::hstring const& port);
        winrt::fire_and_forget OnConnectionReceived(winrt::Windows::Networking::Sockets::StreamSocketListener const& sender, winrt::Windows::Networking::Sockets::StreamSocketListenerConnectionReceivedEventArgs const& args);
        void StopServer();
        void ResetSocket(bool keepListener = true);
        void UpdateUiState(bool isConnecting = false);
        void AppendLog(winrt::hstring const& message);
        bool ValidateEndpoint(winrt::hstring const& address, winrt::hstring const& portText, winrt::hstring& normalizedPort);

        ConnectionMode m_mode{ ConnectionMode::Client };
        winrt::Windows::Networking::Sockets::StreamSocket m_socket{ nullptr };
        winrt::Windows::Storage::Streams::DataWriter m_writer{ nullptr };
        winrt::Windows::Networking::Sockets::StreamSocketListener m_listener{ nullptr };
        winrt::event_token m_listenerToken{};
        bool m_isListenerRegistered{ false };
        bool m_isConnected{ false };
        winrt::apartment_context m_uiContext{};
        winrt::Windows::Foundation::Collections::IObservableVector<winrt::hstring> m_presets{ nullptr };
        winrt::Windows::Storage::StorageFolder m_localFolder{ nullptr };
        winrt::hstring m_presetsFileName{ L"presets.json" };
    };
}

namespace winrt::TCPIP_TESTER::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
