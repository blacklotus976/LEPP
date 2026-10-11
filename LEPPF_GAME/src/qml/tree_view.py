import os

def list_tree(startpath):
    def _list_tree(currentpath):
        entries = []

        for entry in os.listdir(currentpath):
            full_path = os.path.join(currentpath, entry)
            # Add criteria to filter files/folders here:
            if os.path.isdir(full_path):  # Include directories
                entries.append(f"{entry}{{{_list_tree(full_path)}}}")
            elif entry.endswith('.efi') or entry.endswith('.img') or entry.endswith('.cfg'):
                entries.append(entry)  # Include specific file types

        return ', '.join(entries)

    structure = f"{os.path.basename(startpath)}{{{_list_tree(startpath)}}}"
    print(structure)



# Replace 'YOUR_USB_PATH' with the path to your USB device
list_tree('D:/')
