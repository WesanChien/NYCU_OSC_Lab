# Why we need Virtual File System?
User 希望都能呼叫 read(fd, buf, count);
來讀取各種來源的 data(tmpfs 檔案, disk 的檔案, UART 裝置檔案),
VFS 提供共同介面，再把操作交給對應的檔案系統或裝置實作。

# ex71
原測試的流程是：建立檔案 → 寫入 26 bytes → 關閉 → 重新開啟 → 讀回並比較。

