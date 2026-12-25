// Edit and save: the host loads the new library.
#[no_mangle]
pub extern "C" fn tick(frame: &mut i32) {
    *frame += 1;
    println!("frame {}", frame);
}
